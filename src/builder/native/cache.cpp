#include "builder/native/cache.hpp"

#include "base/checksum/sha256.hpp"
#include "base/fileio/file.hpp"
#include "base/logging/log.hpp"

#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <fcntl.h>
#include <nlohmann/json.hpp>
#include <stdexcept>
#include <sys/file.h>
#include <sys/utsname.h>
#include <system_error>
#include <unistd.h>

namespace lightroot {
namespace {
namespace fs = std::filesystem;
using nlohmann::json;
using std::string;

// The cache is private to a trusted user, not an authenticated binary repository.
// Recompute the tree from disk, never use paths supplied by a cached manifest.
json describe(const fs::path& path, bool links) {
    const auto status = fs::symlink_status(path);
    const auto mode = static_cast<unsigned>(status.permissions());
    if (fs::is_directory(status)) {
        return {"directory", mode};
    }
    if (fs::is_regular_file(status)) {
        return {"file", mode, sha256(path)};
    }
    if (links && fs::is_symlink(status)) {
        return {"link", fs::read_symlink(path).string()};
    }
    throw std::runtime_error("Unsupported package input or cache entry: " + path.string());
}

string treeDigest(const fs::path& root, bool links) {
    json files = json::object();
    files["."] = describe(root, links);
    if (fs::is_directory(fs::symlink_status(root))) {
        for (const auto& entry : fs::recursive_directory_iterator(root)) {
            files[entry.path().lexically_relative(root).string()] = describe(entry.path(), links);
        }
    }
    return sha256Bytes(files.dump());
}

string environmentKey(const NativeProfile& profile, const string& arch) {
    struct utsname info{};
    if (uname(&info) != 0) {
        throw std::system_error(errno, std::generic_category(), "uname");
    }
    // Bump the driver revision when the installation or cross environment changes.
    json inputs{{"driver", 1}, {"target", arch}, {"host", info.machine}};
    if (profile.toolchain) {
        const auto& sdk = *profile.toolchain;
        inputs["toolchain"] = {sha256(sdk.input.recipe), sdk.source.download.digest, sdk.cflags};
    }
    // Resolve tools on the same fixed system path as buildEnvironment, not the caller's PATH.
    for (const auto* name : {"cc",       "c++",        "ld",         "as",
                             "ar",       "make",       "cmake",      "ninja",
                             "patch",    "pkg-config", "autoreconf", "autoconf",
                             "automake", "libtoolize", "python3",    "qemu-arm-static",
                             "gzip",     "sh",         "install",    "strip"}) {
        for (const auto* dir : {"/usr/bin", "/bin", "/usr/sbin", "/sbin"}) {
            const auto file = fs::path(dir) / name;
            if (fs::is_regular_file(file)) {
                inputs["tools"][name] = sha256(file);
                break;
            }
        }
    }
    for (const auto* file :
         {"/etc/os-release", "/usr/lib/libc.so.6", "/usr/lib/libstdc++.so.6",
          "/usr/lib/x86_64-linux-gnu/libc.so.6", "/usr/lib/x86_64-linux-gnu/libstdc++.so.6"}) {
        if (fs::is_regular_file(file)) {
            inputs["system"][file] = sha256(file);
        }
    }
    return sha256Bytes(inputs.dump());
}

// Literal recipe-relative arguments such as {recipe}/S10udevd are inputs in their
// own right. Do not hash unrelated siblings or guess what a shell expansion means.
void arguments(json& inputs, const Package& pkg, const Args& args, unsigned jobs) {
    constexpr std::string_view prefix = "{recipe}/";
    for (const auto& arg : args) {
        if (arg.contains("{jobs}")) {
            inputs["jobs"] = jobs;
        }
        const auto start = arg.find("{recipe}");
        if (start == string::npos) {
            continue;
        }
        const std::string_view suffix = std::string_view(arg).substr(start);
        if (!suffix.starts_with(prefix) || suffix.substr(prefix.size()).contains('{')) {
            throw std::invalid_argument("Package cache requires a literal {recipe}/path: " + arg);
        }
        const fs::path relative(suffix.substr(prefix.size()));
        if (relative.empty() || relative.is_absolute() || relative == "." ||
            relative.lexically_normal() != relative || *relative.begin() == "..") {
            throw std::invalid_argument("Invalid cached recipe input: " + arg);
        }
        inputs["additional"][relative.string()] =
            treeDigest(pkg.input.recipe.parent_path() / relative, false);
    }
}

string packageKey(const Package& pkg, const BuildResults& built, const string& environment,
                  unsigned jobs) {
    json inputs{{"environment", environment},
                {"recipe", sha256(pkg.input.recipe)},
                {"source", pkg.source.local.empty() ? pkg.source.download.digest
                                                    : treeDigest(pkg.source.local, false)}};
    if (!pkg.input.config.empty()) {
        inputs["config"] = describe(pkg.input.config, false);
    }
    for (const auto& patch : pkg.patches) {
        inputs["patches"].push_back(describe(patch, false));
    }
    for (const auto& dep : pkg.depends) {
        inputs["dependencies"][dep] = built.packages.at(dep).key;
    }
    arguments(inputs, pkg, pkg.configure_args, jobs);
    for (const auto* phase :
         {&pkg.prepare, &pkg.configure, &pkg.build, &pkg.install, &pkg.post_install}) {
        for (const auto& command : *phase) {
            arguments(inputs, pkg, command, jobs);
        }
    }
    return sha256Bytes(inputs.dump());
}

class KeyLock {
public:
    explicit KeyLock(const fs::path& path)
        : fd_(open(path.c_str(), O_CREAT | O_RDWR | O_CLOEXEC | O_NOFOLLOW, 0600)) {
        if (fd_ < 0 || flock(fd_, LOCK_EX) != 0) {
            const int error = errno;
            if (fd_ >= 0) {
                close(fd_);
            }
            throw std::system_error(error, std::generic_category(), "Locking " + path.string());
        }
    }
    ~KeyLock() { close(fd_); }
    KeyLock(const KeyLock&) = delete;
    KeyLock& operator=(const KeyLock&) = delete;

private:
    int fd_;
};

using Layers = std::map<string, fs::path>;
string manifest(const fs::path& root, const string& key, const Layers& layers) {
    json data{{"key", key}};
    for (const auto& [name, path] : layers) {
        const auto layer = root / name;
        if (!fs::is_directory(fs::symlink_status(layer))) {
            throw std::runtime_error("Missing cached layer: " + layer.string());
        }
        data["layers"][name] = treeDigest(layer, true);
    }
    return data.dump();
}

bool valid(const fs::path& root, const string& key, const Layers& layers) {
    try {
        const auto meta = root / "manifest.json";
        if (!fs::is_directory(fs::symlink_status(root)) ||
            !fs::is_regular_file(fs::symlink_status(meta))) {
            return false;
        }
        for (const auto& file : fs::directory_iterator(root)) {
            if (file.path() != meta && !layers.contains(file.path().filename().string())) {
                return false;
            }
        }
        const auto expected = manifest(root, key, layers);
        return fs::file_size(meta) == expected.size() && readFile(meta) == expected;
    } catch (const std::runtime_error&) {
        return false;
    }
}

void copyTree(const fs::path& source, const fs::path& target) {
    // Never hard-link mutable work files to the cache. Copy links as links, even
    // when a guest absolute link would point outside the build tree on Linux.
    fs::copy(source, target, fs::copy_options::recursive | fs::copy_options::copy_symlinks);
}

void publish(const fs::path& entry, const string& key, const Layers& layers) {
    auto pattern = (entry.parent_path() / ".install-XXXXXX").string();
    if (!mkdtemp(pattern.data())) {
        throw std::system_error(errno, std::generic_category(), "Creating package cache workspace");
    }
    struct Temporary {
        fs::path path;
        ~Temporary() {
            std::error_code ec;
            fs::remove_all(path, ec);
        }
    } temp{pattern};
    for (const auto& [name, path] : layers) {
        copyTree(path, temp.path / name);
    }
    writeFile(temp.path / "manifest.json", manifest(temp.path, key, layers));
    // Swap corrupt entries into the private temporary path for cleanup. A reader
    // using the same key cannot observe a half-written installation.
    const auto flags = fs::exists(fs::symlink_status(entry)) ? RENAME_EXCHANGE : RENAME_NOREPLACE;
    if (renameat2(AT_FDCWD, temp.path.c_str(), AT_FDCWD, entry.c_str(), flags) != 0) {
        throw std::system_error(errno, std::generic_category(), "Publishing " + entry.string());
    }
}

PackageResult reuse(const fs::path& directory, const string& name, const string& key,
                    const Layers& layers, const std::function<void()>& build) {
    const KeyLock lock(directory / (key + ".lock"));
    const auto entry = directory / key;
    if (valid(entry, key, layers)) {
        for (const auto& [kind, path] : layers) {
            copyTree(entry / kind, path);
        }
        log("cache", "Restored " + name);
        return {key, true};
    }
    build();
    publish(entry, key, layers);
    return {key, false};
}
} // namespace

PackageCache::PackageCache(const NativeProfile& profile, const string& architecture)
    : directory_(profile.cache / "packages-v1"),
      environment_(environmentKey(profile, architecture)), jobs_(profile.jobs) {
    fs::create_directories(directory_);
    if (!fs::is_directory(fs::symlink_status(directory_))) {
        throw std::runtime_error("Invalid installation cache directory: " + directory_.string());
    }
}

PackageResult PackageCache::runtime(const fs::path& layer,
                                    const std::function<void()>& build) const {
    return reuse(directory_, "toolchain runtime", sha256Bytes("runtime:" + environment_),
                 {{"runtime", layer}}, build);
}

PackageResult PackageCache::obtain(const Package& pkg, const BuildResults& dependencies,
                                   const fs::path& layer, const fs::path& staging,
                                   const std::function<void()>& build) const {
    const auto key = packageKey(pkg, dependencies, environment_, jobs_);
    Layers layers{{pkg.host ? "host" : "runtime", layer}};
    if (pkg.staging) {
        layers.emplace("staging", staging);
    }
    return reuse(directory_, pkg.name, key, layers, [&] {
        build();
        if (key != packageKey(pkg, dependencies, environment_, jobs_)) {
            throw std::runtime_error("Package inputs changed during build: " + pkg.name);
        }
    });
}
} // namespace lightroot
