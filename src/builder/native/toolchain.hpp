#pragma once

#include "builder/native/recipe.hpp"

namespace lightroot {

/**
 * @file toolchain.hpp
 * @brief SDK installation producing the compiler paths used by package
 * builds.
 */

/**
 * @brief The compiler and sysroot locations a package build runs against.
 */
struct CompilerPaths {
    std::filesystem::path cross, sysroot;
};

/**
 * @brief Unpack the compiler only for builds that need it or export a kit.
 * @param [in] spec The toolchain description from the native profile.
 * @param [in] fetcher The source fetcher used to obtain the SDK.
 * @param [in] work The private work directory of this build.
 * @return The compiler paths of the installed SDK.
 */
[[nodiscard]] CompilerPaths unpackToolchain(const Toolchain& spec, const SourceFetcher& fetcher,
                                            const std::filesystem::path& work);

/**
 * @brief Select the target runtime files and links from a verified compiler sysroot.
 * @param[in] spec The toolchain recipe.
 * @param[in] paths Paths of the extracted compiler.
 * @param[in] runtime New target runtime directory.
 */
void installRuntime(const Toolchain& spec, const CompilerPaths& paths,
                    const std::filesystem::path& runtime);
} // namespace lightroot
