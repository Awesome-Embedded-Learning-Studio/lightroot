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
 * @brief Select the runtime layer from a verified SDK. The SDK itself is
 * never a guest layer.
 * @param [in] spec The toolchain description from the native profile.
 * @param [in] fetcher The source fetcher used to obtain the SDK.
 * @param [in] work The private work directory of this build.
 * @param [in] runtime The runtime layer directory.
 * @return The compiler paths of the installed SDK.
 */
[[nodiscard]] CompilerPaths installToolchain(const Toolchain& spec, const SourceFetcher& fetcher,
                                             const std::filesystem::path& work,
                                             const std::filesystem::path& runtime);
} // namespace lightroot
