#pragma once

#include "base/process/command.hpp"

namespace lightroot {
/**
 * @file install.hpp
 * @brief Publish a package's private install tree to the appropriate build prefix.
 */

/**
 * @brief Copy an installed layer without following symlinks or overwriting other packages.
 * @param[in] from Package installation root.
 * @param[in] to Shared prefix or new runtime layer.
 * @param[in] runtime Omit development files and documentation for a runtime layer.
 */
void copyInstallation(const std::filesystem::path& from, const std::filesystem::path& to,
                      bool runtime = false);

/**
 * @brief Copy selected runtime files and symlinks into a fresh private layer.
 * @param[in] from SDK sysroot or full package installation.
 * @param[in] to Empty target layer.
 * @param[in] include Relative filename patterns, where wildcards do not match slashes.
 * @param[in] exclude Relative patterns to omit from the selection.
 */
void selectRuntime(const std::filesystem::path& from, const std::filesystem::path& to,
                   const Args& include, const Args& exclude = {});

/**
 * @brief Strip only ELF files in a private target layer, never the SDK or staging directory.
 * @param[in] layer Private runtime layer.
 * @param[in] cross Cross compiler prefix, empty for a local build.
 * @param[in] env Clean build environment.
 */
void stripInstallation(const std::filesystem::path& layer, const std::filesystem::path& cross,
                       const Env& env);
} // namespace lightroot
