#include "builder/native/package_builder.hpp"

#include "base/logging/log.hpp"
#include "base/process/hook.hpp"

#include <cstdint>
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
        }
        drain();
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
} // namespace

fs::path PackageBuilder::build(const Package& package) const {
    log("package", package.name + " " + package.version);
    const auto source =
        fetcher_.unpack(package.source, context_.work / package.name, package.input.archive);
    const auto layer = context_.layers / package.name;
    fs::create_directory(layer);
    const Env slots{{"config", package.input.config.string()},
                    {"destdir", layer.string()},
                    {"jobs", std::to_string(context_.jobs)},
                    {"recipe", package.input.recipe.parent_path().string()},
                    {"cross", context_.compiler.cross.string()},
                    {"sysroot", context_.compiler.sysroot.string()}};
    auto env = buildEnvironment(context_.work, context_.architecture);
    env["LIGHTROOT_DEPS"] = context_.layers.string();
    for (const auto* command : {&package.configure, &package.build, &package.install}) {
        if (command->empty()) {
            continue;
        }
        Args step;
        for (const auto& arg : *command) {
            step.push_back(argument(arg, slots));
        }
        Command(std::move(step), env, {.directory = source, .clean = true}).run();
    }
    if (!fs::is_directory(fs::symlink_status(layer)) || fs::is_empty(layer)) {
        throw std::runtime_error("Package installed no files: " + package.name);
    }
    return layer;
}

void buildNative(const NativeProfile& profile, const std::string& architecture,
                 const fs::path& work, std::vector<fs::path>& layers) {
    const BuildOrder order(profile.packages);
    const SourceFetcher fetcher(profile.cache);
    BuildContext context{.work = work / "sources",
                         .layers = work / "packages",
                         .compiler = {},
                         .architecture = architecture,
                         .jobs = profile.jobs};
    fs::create_directory(context.work);
    fs::create_directory(context.layers);
    if (profile.toolchain) {
        const auto runtime = work / "runtime";
        context.compiler = installToolchain(*profile.toolchain, fetcher, work / "sdk", runtime);
        layers.push_back(runtime);
    }
    const PackageBuilder builder(context, fetcher);
    for (const auto* pkg : order.packages()) {
        layers.push_back(builder.build(*pkg));
    }
}
} // namespace lightroot
