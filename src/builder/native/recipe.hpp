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
    Args configure, build, install;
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
    unsigned jobs = 1;
    std::optional<Toolchain> toolchain;
    std::vector<Package> packages;
};

} // namespace lightroot
