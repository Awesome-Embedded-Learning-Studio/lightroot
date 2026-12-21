#pragma once

#include "builder/native/recipe.hpp"

#include <nlohmann/json.hpp>

namespace lightroot {

/// Export the verified compiler and merged development trees before the workspace expires.
void exportSdk(const NativeProfile& profile, const std::filesystem::path& work,
               const std::filesystem::path& output, const nlohmann::json& record);

} // namespace lightroot
