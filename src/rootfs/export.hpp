#pragma once

#include "rootfs/assembly.hpp"

#include <cstddef>
#include <filesystem>

namespace lightroot::rootfs {

/**
 * @file export.hpp
 * @brief Copying an assembled tree out to a host directory.
 */

/**
 * @brief What a directory export could and could not reproduce on the host.
 */
struct DirectoryExport {
    bool ownership_preserved = false;
    std::size_t skipped_devices = 0;
    std::size_t stripped_setid = 0;
};

/**
 * @brief Export an assembled tree to a new directory in a private workspace.
 * Device nodes and setuid/setgid bits stay in the archive only. Only root can
 * restore guest ownership. Guest symlinks are copied verbatim, never traversed.
 * @param[in] tree The assembled tree to export.
 * @param[in] destination The new directory to fill.
 * @return What the export could not reproduce.
 */
[[nodiscard]] DirectoryExport exportDirectory(const Tree& tree,
                                              const std::filesystem::path& destination);

} // namespace lightroot::rootfs
