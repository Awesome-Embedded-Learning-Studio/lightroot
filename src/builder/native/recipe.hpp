#pragma once

#include "base/process/command.hpp"
#include "source/source.hpp"

#include <optional>

namespace lightroot {

/**
 * @file recipe.hpp
 * @brief Data descriptions of the [native] domain: recipes, packages,
 * toolchains and the native profile.
 */

/**
 * @brief The input block shared by packages and toolchains: the [native]
 * selection names a recipe and may supply an offline archive (archive or
 * archive_dir) and a board configuration (config).
 */
struct RecipeInput {
    std::filesystem::path recipe, archive, config;
};

/**
 * @brief One native package built from its recipe: identity, dependencies
 * (depends) and the configure/build/install command lists from the recipe.
 */
struct Package {
    RecipeInput input;
    Source source;
    std::string name, version;
    std::vector<std::string> depends;
    bool host = false, staging = false, autotools = false, cmake = false, strip = false;
    bool preserve_existing = false;
    std::vector<std::filesystem::path> patches;
    Args configure_args, runtime_files;
    std::vector<Args> prepare, configure, build, install, post_install;
};

/**
 * @brief One cross toolchain built from its recipe: target architecture,
 * cross_prefix, sysroot, the runtime file list, the exclude list and the
 * links map.
 */
struct Toolchain {
    RecipeInput input;
    Source source;
    std::string architecture, cross_prefix, sysroot;
    Args cflags;
    bool strip = false;
    std::vector<std::string> runtime_files, exclude;
    std::map<std::filesystem::path, std::filesystem::path> links;
};

/**
 * @brief The parsed [native] domain: the package cache directory (cache),
 * the parallel job count (jobs), the optional [toolchain] and the package
 * list in document order.
 */
struct NativeProfile {
    std::filesystem::path cache;
    bool package_cache = false, export_sdk = false, sdk_archive = false;
    unsigned jobs = 1;
    std::optional<Toolchain> toolchain;
    std::vector<Package> packages;
};

} // namespace lightroot
