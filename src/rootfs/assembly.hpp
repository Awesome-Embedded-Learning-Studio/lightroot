#pragma once

#include <cstdint>
#include <filesystem>
#include <map>
#include <optional>
#include <sys/stat.h>
#include <vector>

namespace lightroot::rootfs {

/**
 * @file assembly.hpp
 * @brief Types for assembling a guest root filesystem tree and writing it as a tar archive.
 */

/**
 * @brief A permission rule applied to guest paths after the tree is assembled.
 *
 * Target paths are absolute within the guest, never paths to create on the host.
 */
struct Permissions {
    std::filesystem::path path;
    std::optional<std::uint32_t> uid, gid, mode;
    bool recursive = false;
};

/**
 * @brief A device node family to create inside the guest root filesystem.
 */
struct Device {
    std::filesystem::path path;
    bool block = false;
    unsigned major_number = 0, minor_number = 0;
    std::uint32_t uid = 0, gid = 0;
    unsigned mode = 0600;
    /**
     * @brief If present, append the index to the path, even for a single device.
     */
    std::optional<unsigned> start;
    unsigned count = 1, step = 1;
};

/**
 * @brief The declarative description of a root filesystem: layers, directories,
 * files, links, device nodes and permission rules.
 */
struct Assembly {
    std::vector<std::filesystem::path> layers, directories;
    std::map<std::filesystem::path, std::filesystem::path> files, links;
    std::vector<Device> devices;
    std::vector<Permissions> permissions;
};

/**
 * @brief One archive entry: its metadata plus the source path or symlink target.
 */
struct Entry {
    std::filesystem::path source, link;
    mode_t mode = 0;
    std::uint32_t uid = 0, gid = 0;
    unsigned major_number = 0, minor_number = 0;
};

/**
 * @brief The assembled tree, ordered by guest path so a parent precedes its
 * children in the archive.
 */
using Tree = std::map<std::filesystem::path, Entry>;

/**
 * @brief Merge trusted input trees into a tree ordered by guest path.
 * @param[in] spec The assembly description to materialize.
 * @return The assembled tree of entries.
 *
 * Does not follow target symlinks and does not create device nodes.
 */
[[nodiscard]] Tree assemble(const Assembly& spec);

/**
 * @brief Write the tree as a new, plain tar archive.
 * @param[in] tree The assembled tree to serialize.
 * @param[in] destination Path of the tar file to create.
 *
 * Neither the inputs nor their owners are changed.
 */
void writeArchive(const Tree& tree, const std::filesystem::path& destination);

} // namespace lightroot::rootfs
