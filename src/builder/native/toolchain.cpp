#include "builder/native/toolchain.hpp"

#include "builder/native/install.hpp"

#include <stdexcept>

namespace lightroot {
namespace fs = std::filesystem;

CompilerPaths unpackToolchain(const Toolchain& spec, const SourceFetcher& fetcher,
                              const fs::path& work) {
    const auto root = fetcher.unpack(spec.source, work, spec.input.archive);
    CompilerPaths paths{.cross = root / spec.cross_prefix, .sysroot = root / spec.sysroot};
    if (!fs::is_directory(paths.sysroot) || !fs::is_directory(paths.cross.parent_path())) {
        throw std::runtime_error("SDK layout does not match " + spec.input.recipe.string());
    }
    return paths;
}

void installRuntime(const Toolchain& spec, const CompilerPaths& paths, const fs::path& runtime) {
    fs::create_directory(runtime);
    if (!spec.runtime_files.empty()) {
        selectRuntime(paths.sysroot, runtime, spec.runtime_files, spec.exclude);
    }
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
}
} // namespace lightroot
