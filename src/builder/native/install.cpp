#include "builder/native/install.hpp"

#include <algorithm>
#include <fnmatch.h>
#include <fstream>
#include <stdexcept>

namespace lightroot {
namespace {
namespace fs = std::filesystem;

bool developmentFile(const fs::path& path) {
    return path == "usr/include" || path == "usr/share/doc" || path == "usr/share/info" ||
           path == "usr/share/man" || path == "usr/share/aclocal" || path == "usr/lib/cmake" ||
           path == "usr/share/cmake" || path.filename() == "pkgconfig" ||
           path.extension() == ".a" ||
           (path.parent_path() == "usr/bin" && path.filename().string().ends_with("-config"));
}

bool matches(const Args& patterns, const fs::path& path) {
    return std::ranges::any_of(patterns, [&](const std::string& pattern) {
        return fnmatch(pattern.c_str(), path.c_str(), FNM_PATHNAME) == 0;
    });
}
} // namespace

void selectRuntime(const fs::path& from, const fs::path& to, const Args& include,
                   const Args& exclude) {
    if (!fs::is_directory(fs::symlink_status(to)) || !fs::is_empty(to)) {
        throw std::runtime_error("Expected an empty runtime layer: " + to.string());
    }
    bool installed = false;
    for (const auto& item : fs::recursive_directory_iterator(from)) {
        const auto relative = item.path().lexically_relative(from);
        if (!matches(include, relative) || matches(exclude, relative)) {
            continue;
        }
        const auto target = to / relative;
        fs::create_directories(target.parent_path());
        if (item.is_symlink()) {
            fs::copy_symlink(item.path(), target);
        } else if (item.is_regular_file()) {
            fs::copy_file(item.path(), target);
        } else {
            throw std::runtime_error("Not a runtime file: " + item.path().string());
        }
        installed = true;
    }
    if (!installed) {
        throw std::runtime_error("No files matched the runtime selection in " + from.string());
    }
}

void copyInstallation(const fs::path& from, const fs::path& to, bool runtime) {
    if (!fs::is_directory(fs::symlink_status(from)) || !fs::is_directory(fs::symlink_status(to))) {
        throw std::runtime_error("Expected installation directories: " + from.string() + " -> " +
                                 to.string());
    }
    // Parents are visited before children. A symlink may never stand in for a directory,
    // including when the link came from an earlier package in the shared prefix.
    for (auto it = fs::recursive_directory_iterator(from); it != fs::recursive_directory_iterator{};
         ++it) {
        const auto relative = it->path().lexically_relative(from);
        // Installed libtool archives embed the guest /usr/lib as an absolute host path.
        // Let consumers resolve libraries through pkg-config and the staging linker path.
        if (relative.extension() == ".la" || (runtime && developmentFile(relative))) {
            it.disable_recursion_pending();
            continue;
        }
        const auto dest = to / relative;
        const auto status = it->symlink_status();
        const auto existing = fs::symlink_status(dest);
        if (fs::is_directory(status) && fs::is_directory(existing)) {
            continue;
        }
        if (fs::exists(existing)) {
            throw std::runtime_error("Conflicting package installation: " + dest.string());
        }
        if (fs::is_directory(status)) {
            fs::create_directory(dest);
        } else if (fs::is_symlink(status)) {
            fs::copy_symlink(it->path(), dest);
        } else if (fs::is_regular_file(status)) {
            fs::copy_file(it->path(), dest);
        } else {
            throw std::runtime_error("Unsupported package entry: " + it->path().string());
        }
    }
}

void stripInstallation(const fs::path& layer, const fs::path& cross, const Env& env) {
    Args args{cross.string() + "strip", "--strip-unneeded"};
    for (const auto& item : fs::recursive_directory_iterator(layer)) {
        if (!fs::is_regular_file(item.symlink_status())) {
            continue;
        }
        std::ifstream file(item.path(), std::ios::binary);
        char magic[4];
        if (file.read(magic, sizeof magic) && std::string_view(magic, 4) == "\177ELF") {
            args.push_back(item.path().string());
        }
    }
    if (args.size() > 2) {
        Command(std::move(args), env, {.directory = layer, .clean = true}).run();
    }
}
} // namespace lightroot
