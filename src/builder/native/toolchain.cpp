#include "builder/native/toolchain.hpp"

#include <algorithm>
#include <fnmatch.h>
#include <stdexcept>

namespace lightroot {
namespace {
namespace fs = std::filesystem;

bool matches(const std::vector<std::string>& patterns, const fs::path& path) {
    return std::ranges::any_of(patterns, [&](const std::string& pattern) {
        return fnmatch(pattern.c_str(), path.c_str(), FNM_PATHNAME) == 0;
    });
}

void installFiles(const Toolchain& spec, const fs::path& sysroot, const fs::path& runtime) {
    if (spec.runtime_files.empty()) {
        return;
    }
    bool installed = false;
    for (const auto& item : fs::recursive_directory_iterator(sysroot)) {
        const auto relative = item.path().lexically_relative(sysroot);
        if (!matches(spec.runtime_files, relative) || matches(spec.exclude, relative)) {
            continue;
        }
        const auto target = runtime / relative;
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
        throw std::runtime_error("No SDK files matched the runtime selection");
    }
}
} // namespace

CompilerPaths installToolchain(const Toolchain& spec, const SourceFetcher& fetcher,
                               const fs::path& work, const fs::path& runtime) {
    const auto root = fetcher.unpack(spec.source, work, spec.input.archive);
    CompilerPaths paths{.cross = root / spec.cross_prefix, .sysroot = root / spec.sysroot};
    if (!fs::is_directory(paths.sysroot) || !fs::is_directory(paths.cross.parent_path())) {
        throw std::runtime_error("SDK layout does not match " + spec.input.recipe.string());
    }
    fs::create_directory(runtime);
    installFiles(spec, paths.sysroot, runtime);
    // Declare links last, and never write through links from the SDK or from other rules.
    for (const auto& [guest, target] : spec.links) {
        auto parent = runtime;
        for (const auto& part : guest.relative_path().parent_path()) {
            parent /= part;
            if (fs::is_symlink(fs::symlink_status(parent))) {
                throw std::runtime_error("Symlink in runtime parent: " + guest.string());
            }
            fs::create_directory(parent);
        }
        fs::create_symlink(target, parent / guest.filename());
    }
    return paths;
}
} // namespace lightroot
