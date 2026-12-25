#pragma once

#include "builder/native/recipe.hpp"

#include <filesystem>
#include <string_view>

namespace lightroot {

/**
 * @file sdk.hpp
 * @brief Export cross-development files separately from the target runtime.
 */

/**
 * @brief Publish the verified compiler and development trees before the workspace expires.
 * @param[in] profile Native inputs, including an external toolchain.
 * @param[in] work Build workspace with the SDK, host and staging directories.
 * @param[in] output Private output directory, published by the caller on success.
 * @param[in] record Serialized build record for the SDK manifest.
 */
void exportSdk(const NativeProfile& profile, const std::filesystem::path& work,
               const std::filesystem::path& output, std::string_view record);

} // namespace lightroot
