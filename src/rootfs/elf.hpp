#pragma once

#include <filesystem>
#include <string>
#include <vector>

namespace lightroot::rootfs {

/**
 * @file elf.hpp
 * @brief Configuration for the ELF checks run inside the guest.
 */

/**
 * @brief Configuration for the ELF checks run inside the guest.
 *
 * All paths are inside the guest. An empty search list selects the target's
 * default library directories. Static checks require a non-PIE ET_EXEC image.
 */
struct ElfChecks {
    std::string architecture;
    std::vector<std::filesystem::path> programs, static_programs, library_dirs;
};

} // namespace lightroot::rootfs
