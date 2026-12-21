#pragma once

#include "base/process/hook.hpp"
#include "builder/native/recipe.hpp"
#include "builder/profile.hpp"
#include "image/ext2.hpp"
#include "rootfs/assembly.hpp"
#include "rootfs/elf.hpp"

#include <optional>
#include <variant>

namespace lightroot {

/**
 * @file assembly.hpp
 * @brief The [assemble] task profile and the entry point that runs it.
 */

/**
 * @brief The parse result of the whole [assemble] domain. Local layers stand
 * alone or get extended by a native build ([native]) and project hooks.
 */
struct AssemblyProfile {
    rootfs::Assembly inputs;
    std::filesystem::path output;
    bool export_directory = false;
    std::vector<std::filesystem::path> required;
    rootfs::ElfChecks elf;
    std::optional<NativeProfile> native;
    std::optional<Hook> overlay, post_image;
    std::optional<image::Ext2Options> ext2;
};

using TaskProfile = std::variant<Profile, AssemblyProfile>;

/**
 * @brief Parses a task TOML document: a document containing [assemble]
 * becomes an AssemblyProfile, anything else a build Profile.
 * @param [in] source The task TOML text.
 * @return The parsed profile, either variant.
 * @throws std::invalid_argument On missing, unknown or malformed keys.
 */
[[nodiscard]] TaskProfile parseTask(std::string_view source);

/**
 * @brief Assembles the output image from the local layers and the optional
 * native packages, running the ELF checks and the hooks on the way.
 * @param [in] profile The parsed assembly profile.
 */
void runAssembly(const AssemblyProfile& profile);

} // namespace lightroot
