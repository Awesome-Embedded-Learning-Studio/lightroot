#include "builder/native/package_builder.hpp"

#include "base/logging/log.hpp"
#include "base/process/hook.hpp"
#include "builder/native/cache.hpp"
#include "builder/native/install.hpp"

#include <cstdint>
#include <fstream>
#include <set>
#include <stdexcept>

namespace lightroot {
namespace {
namespace fs = std::filesystem;

// Substitute only known argument slots, once. Never tokenize values or pass them to a shell.
std::string argument(std::string_view text, const Env& slots) {
    std::string result;
    while (!text.empty()) {
        const auto open = text.find('{');
        result += text.substr(0, open);
        if (open == text.npos) {
            break;
        }
        text.remove_prefix(open + 1);
        const auto end = text.find('}');
        const auto name = std::string(text.substr(0, end));
        const auto it = slots.find(name);
        if (end == text.npos || it == slots.end() || it->second.empty()) {
            throw std::invalid_argument("Unknown or unavailable package argument: " + name);
        }
        result += it->second;
        text.remove_prefix(end + 1);
    }
    return result;
}

class BuildOrder {
public:
    explicit BuildOrder(const std::vector<Package>& packages) {
        for (const auto& pkg : packages) {
            if (!by_name_.emplace(pkg.name, &pkg).second) {
                throw std::invalid_argument("Duplicate package: " + pkg.name);
            }
        }
        for (const auto& pkg : packages) {
            const auto& state = state_[pkg.name];
            if (state == State::Done) {
                continue;
            }
            state_[pkg.name] = State::Visiting;
            stack_.push_back(Frame{.pkg = &pkg, .next = 0});
            drain();
        }
    }
    [[nodiscard]] const auto& packages() const { return order_; }

private:
    enum class State : std::uint8_t { Unseen, Visiting, Done };
    struct Frame {
        const Package* pkg;
        std::size_t next;
    };

    void drain() {
        while (!stack_.empty()) {
            auto& top = stack_.back();
            if (top.next < top.pkg->depends.size()) {
                const auto& name = top.pkg->depends[top.next];
                ++top.next;
                const auto it = by_name_.find(name);
                if (it == by_name_.end()) {
                    throw std::invalid_argument(top.pkg->name + " requires missing package " +
                                                name);
                }
                const Package* dependency = it->second;
                if (top.pkg->host && !dependency->host) {
                    throw std::invalid_argument("Host package " + top.pkg->name +
                                                " depends on target package " + name);
                }
                auto& state = state_[dependency->name];
                if (state == State::Done) {
                    continue;
                }
                if (state == State::Visiting) {
                    throw std::invalid_argument("Dependency cycle at " + dependency->name);
                }
                state = State::Visiting;
                stack_.push_back(Frame{.pkg = dependency, .next = 0});
                continue;
            }
            state_[top.pkg->name] = State::Done;
            order_.push_back(top.pkg);
            stack_.pop_back();
        }
    }

    std::vector<Frame> stack_;
    std::map<std::string, const Package*> by_name_;
    std::map<std::string, State> state_;
    std::vector<const Package*> order_;
};

Env packageEnvironment(const BuildContext& context, const Package& package) {
    auto env = buildEnvironment(context.work, context.architecture);
    env["LIGHTROOT_DEPS"] = context.dependencies.string();
    env["PATH"] = (context.host / "bin").string() + ":" + env.at("PATH");
    if (package.host) {
        env["LD_LIBRARY_PATH"] = (context.host / "lib").string();
        return env;
    }
    const auto& prefix = context.compiler.cross;
    if (!prefix.empty()) {
        env["LIGHTROOT_SYSROOT"] = context.compiler.sysroot.string();
        env["LIGHTROOT_STAGING"] = context.staging.string();
        env["PATH"] += ":" + prefix.parent_path().string();
        env["CROSS_COMPILE"] = prefix.string();
        for (const auto& [name, tool] : Env{{"CC", "gcc"},
                                            {"CXX", "g++"},
                                            {"AR", "ar"},
                                            {"RANLIB", "ranlib"},
                                            {"STRIP", "strip"},
                                            {"NM", "nm"},
                                            {"OBJCOPY", "objcopy"}}) {
            env[name] = prefix.string() + tool;
        }
    }
    const auto root = context.staging.string();
    const auto lib = root + "/usr/lib";
    env["PKG_CONFIG_SYSROOT_DIR"] = root;
    env["PKG_CONFIG_LIBDIR"] =
        lib + "/pkgconfig:" + root + "/usr/share/pkgconfig:" + root + "/lib/pkgconfig";
    env["CPPFLAGS"] = "-I" + root + "/usr/include";
    env["LDFLAGS"] =
        "-L" + lib + " -L" + root + "/lib -Wl,-rpath-link," + lib + ":" + root + "/lib";
    std::string flags = "-O2";
    if (package.cmake && !prefix.empty()) {
        // GCC can embed __FILE__ from both the SDK headers and generated C++.
        flags += " -ffile-prefix-map=" + context.work.parent_path().string() + "=.";
    }
    for (const auto& flag : context.cflags) {
        flags += " " + flag;
    }
    env["CFLAGS"] = env["CXXFLAGS"] = flags;
    return env;
}

// CMake also loads this file in try_compile subprojects. Resolve all paths from
// the clean child environment, not the working directory of a particular probe.
void configureCMake(const Package& package, const BuildContext& context, const fs::path& source,
                    const fs::path& build, const Env& env, const Env& slots) {
    Args args{"cmake",
              "-S",
              source.string(),
              "-B",
              build.string(),
              "-G",
              "Ninja",
              "-DCMAKE_BUILD_TYPE=Release",
              "-DCMAKE_INSTALL_LIBDIR=lib",
              "-DCMAKE_INSTALL_PREFIX=" + (package.host ? context.host.string() : "/usr")};
    if (!package.host && !context.compiler.cross.empty()) {
        const auto toolchain = build / "lightroot-toolchain.cmake";
        std::ofstream config;
        config.exceptions(std::ios::failbit | std::ios::badbit);
        config.open(toolchain, std::ios::noreplace);
        config << R"cmake(set(CMAKE_SYSTEM_NAME Linux)
set(CMAKE_SYSTEM_PROCESSOR "$ENV{LIGHTROOT_ARCH}")
set(CMAKE_C_COMPILER "$ENV{CC}")
set(CMAKE_CXX_COMPILER "$ENV{CXX}")
set(CMAKE_SYSROOT "$ENV{LIGHTROOT_SYSROOT}")
set(CMAKE_FIND_ROOT_PATH "$ENV{LIGHTROOT_STAGING}" "${CMAKE_SYSROOT}")
set(CMAKE_FIND_ROOT_PATH_MODE_PROGRAM NEVER)
set(CMAKE_FIND_ROOT_PATH_MODE_LIBRARY ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_INCLUDE ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_PACKAGE ONLY)
)cmake";
        config.close();
        args.push_back("-DCMAKE_TOOLCHAIN_FILE=" + toolchain.string());
        args.emplace_back("-DCMAKE_SKIP_INSTALL_RPATH=ON");
    }
    for (const auto& arg : package.configure_args) {
        args.push_back(argument(arg, slots));
    }
    Command(std::move(args), env, {.directory = build, .clean = true}).run();
}

// Keep commands as argv vectors, including when individual managed steps are overridden.
void runSteps(const Package& package, const BuildContext& context, const fs::path& source,
              const fs::path& dest, const Env& env) {
    const auto cross = package.host ? fs::path{} : context.compiler.cross;
    auto triplet = cross.filename().string();
    if (triplet.ends_with('-')) {
        triplet.pop_back();
    }
    const auto build = context.work.parent_path() / "build" / package.name;
    fs::create_directories(build);
    const Env slots{{"config", package.input.config.string()},
                    {"srcdir", source.string()},
                    {"builddir", build.string()},
                    {"destdir", dest.string()},
                    {"jobs", std::to_string(context.jobs)},
                    {"host", context.host.string()},
                    {"recipe", package.input.recipe.parent_path().string()},
                    {"cross", cross.string()},
                    {"triplet", triplet},
                    {"staging", context.staging.string()},
                    {"sysroot", package.host ? "" : context.compiler.sysroot.string()}};
    const Execution execution{.directory = source, .clean = true};
    auto run = [&](const std::vector<Args>& commands) {
        for (auto step : commands) {
            for (auto& arg : step) {
                arg = argument(arg, slots);
            }
            Command(std::move(step), env, execution).run();
        }
    };
    for (const auto& patch : package.patches) {
        Command({"patch", "--batch", "--forward", "-F0", "-p1", "-i", patch.string()}, env,
                execution)
            .run();
    }
    run(package.prepare);
    if (package.cmake) {
        configureCMake(package, context, source, build, env, slots);
    } else if (package.autotools) {
        Args configure{"./configure"};
        if (package.host) {
            configure.emplace_back("--prefix={host}");
        } else {
            if (!cross.empty()) {
                configure.emplace_back("--host={triplet}");
            }
            configure.insert(configure.end(),
                             {"--prefix=/usr", "--sysconfdir=/etc", "--localstatedir=/var"});
        }
        configure.insert(configure.end(), package.configure_args.begin(),
                         package.configure_args.end());
        run({configure});
    } else {
        run(package.configure);
    }
    if (package.cmake && package.build.empty()) {
        run({{"cmake", "--build", "{builddir}", "--parallel", "{jobs}"}});
    } else if (package.autotools && package.build.empty()) {
        run({{"make", "-j{jobs}"}});
    } else {
        run(package.build);
    }
    if (!package.install.empty()) {
        run(package.install);
    } else {
        // Preserve the prefix baked into host executables while installing privately.
        const auto temp = package.host ? build / ".host-install" : dest;
        if (package.host) {
            fs::create_directory(temp);
        }
        if (package.cmake) {
            auto install_env = env;
            install_env["DESTDIR"] = temp.string();
            Command({"cmake", "--install", build.string()}, std::move(install_env), execution)
                .run();
        } else {
            Command({"make", "DESTDIR=" + temp.string(), "install"}, env, execution).run();
        }
        if (package.host) {
            copyInstallation(temp / context.host.relative_path(), dest);
        }
    }
    run(package.post_install);
}

// Cache keys name only declared dependencies. Limit automatic discovery to those
// packages as well, including host code generators required transitively by Qt.
BuildContext dependencyView(const BuildContext& base, const Package& pkg,
                            const std::map<std::string, const Package*>& built) {
    const auto work = base.work.parent_path();
    const auto view = work / "views" / pkg.name;
    auto context = base;
    context.host = view / "host";
    context.staging = view / "staging";
    context.dependencies = view / "packages";
    fs::create_directories(context.host);
    fs::create_directory(context.staging);
    fs::create_directory(context.dependencies);
    std::set<std::string> seen;
    auto pending = pkg.depends;
    while (!pending.empty()) {
        const auto name = pending.back();
        pending.pop_back();
        if (!seen.insert(name).second) {
            continue;
        }
        const auto& dep = *built.at(name);
        pending.insert(pending.end(), dep.depends.begin(), dep.depends.end());
        const auto layer = base.layers / name;
        // A consumer may edit files under LIGHTROOT_DEPS. Never let those edits
        // reach the original layer that will be used to assemble the final image.
        fs::copy(layer, context.dependencies / name,
                 fs::copy_options::recursive | fs::copy_options::copy_symlinks);
        if (dep.host) {
            copyInstallation(layer, context.host);
        } else if (dep.staging) {
            copyInstallation(work / "development" / name, context.staging);
        }
    }
    return context;
}
} // namespace

fs::path PackageBuilder::build(const Package& package) const {
    log("package", package.name + " " + package.version);
    const auto source =
        fetcher_.unpack(package.source, context_.work / package.name, package.input.archive);
    const auto layer = context_.layers / package.name;
    fs::create_directory(layer);
    const auto dest =
        package.staging ? context_.work.parent_path() / "development" / package.name : layer;
    if (package.staging) {
        fs::create_directory(dest);
    }
    const auto env = packageEnvironment(context_, package);
    runSteps(package, context_, source, dest, env);
    if (!fs::is_directory(fs::symlink_status(dest)) || fs::is_empty(dest)) {
        throw std::runtime_error("Package installed no files: " + package.name);
    }
    if (package.staging) {
        if (package.runtime_files.empty()) {
            copyInstallation(dest, layer, true);
        } else {
            selectRuntime(dest, layer, package.runtime_files);
        }
    }
    if (package.strip) {
        stripInstallation(layer, context_.compiler.cross, env);
    }
    return layer;
}

BuildResults buildNative(const NativeProfile& profile, const std::string& architecture,
                         const fs::path& work, std::vector<fs::path>& layers) {
    const BuildOrder order(profile.packages);
    const SourceFetcher fetcher(profile.cache);
    BuildContext context{.work = work / "sources",
                         .layers = work / "packages",
                         .host = work / "host",
                         .staging = work / "staging",
                         .dependencies = work / "packages",
                         .compiler = {},
                         .cflags = {},
                         .architecture = architecture,
                         .jobs = profile.jobs};
    fs::create_directory(context.work);
    fs::create_directory(context.layers);
    fs::create_directory(context.host);
    fs::create_directory(context.staging);
    fs::create_directory(work / "development");
    std::optional<PackageCache> cache;
    if (profile.package_cache) {
        cache.emplace(profile, architecture);
    }
    BuildResults results;
    const auto ensure_compiler = [&] {
        if (profile.toolchain && context.compiler.cross.empty()) {
            context.compiler = unpackToolchain(*profile.toolchain, fetcher, work / "sdk");
            context.cflags = profile.toolchain->cflags;
        }
    };
    if (profile.toolchain) {
        const auto runtime = work / "runtime";
        const auto build_runtime = [&] {
            ensure_compiler();
            installRuntime(*profile.toolchain, context.compiler, runtime);
            if (profile.toolchain->strip) {
                stripInstallation(runtime, context.compiler.cross,
                                  buildEnvironment(work, architecture));
            }
        };
        if (cache) {
            results.runtime = cache->runtime(runtime, build_runtime);
        } else {
            build_runtime();
        }
        if (profile.export_sdk) {
            ensure_compiler();
        }
        layers.push_back(runtime);
    }
    std::map<std::string, const Package*> built;
    for (const auto* pkg : order.packages()) {
        const auto layer = context.layers / pkg->name;
        const auto development = work / "development" / pkg->name;
        if (cache) {
            const auto result = cache->obtain(*pkg, results, layer, development, [&] {
                if (!pkg->host) {
                    ensure_compiler();
                }
                const auto view = dependencyView(context, *pkg, built);
                (void)PackageBuilder(view, fetcher).build(*pkg);
            });
            results.packages.emplace(pkg->name, result);
        } else {
            (void)PackageBuilder(context, fetcher).build(*pkg);
        }
        built.emplace(pkg->name, pkg);
        if (!cache || profile.export_sdk) {
            if (pkg->host) {
                copyInstallation(layer, context.host);
            } else if (pkg->staging) {
                copyInstallation(development, context.staging);
            }
        }
        if (!pkg->host) {
            layers.push_back(layer);
        }
    }
    return results;
}
} // namespace lightroot
