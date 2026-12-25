#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <map>
#include <optional>
#include <set>
#include <vector>

namespace lightroot::rootfs {

/**
 * @file assembly.hpp
 * @brief Types for assembling a guest root filesystem tree.
 */

/**
 * @brief The longest guest pathname accepted in a tree, an archive or a check.
 */
constexpr std::size_t MAX_PATH_LENGTH = 4096;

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
    std::optional<unsigned> start = {};
    unsigned count = 1, step = 1;
};

/**
 * @brief The declarative description of a root filesystem: layers, directories,
 * files, links, device nodes and permission rules.
 */
struct Assembly {
    std::vector<std::filesystem::path> layers, directories;
    /// These layers supply missing leaves without replacing existing programs or links.
    std::set<std::filesystem::path> preserve_existing_layers;
    std::map<std::filesystem::path, std::filesystem::path> files, links;
    std::vector<Device> devices;
    std::vector<Permissions> permissions;
    /// Optional plain tar from an earlier assembly, below all other layers.
    std::filesystem::path base_archive;
};

/**
 * @brief One archive entry: its metadata plus the source path or symlink target.
 *
 * mode carries the type bits and the permission bits, never setuid or setgid
 * inherited from the host.
 */
struct Entry {
    std::filesystem::path source, link;
    std::uint32_t mode = 0;
    std::uint32_t uid = 0, gid = 0;
    unsigned major_number = 0, minor_number = 0;
};

/**
 * @brief The assembled tree, ordered by guest path so a parent precedes its
 * children in the archive.
 */
using Tree = std::map<std::filesystem::path, Entry>;

/**
 * @brief Import a plain archive produced by writeArchive into a guest tree.
 * Only regular file bytes are stored in the empty, private work directory.
 * Keep that directory alive for as long as the tree's sources are needed.
 */
[[nodiscard]] Tree importArchive(const std::filesystem::path& archive,
                                 const std::filesystem::path& work);

/**
 * @brief Merge trusted input trees into a tree ordered by guest path.
 * @param[in] spec The assembly description to materialize.
 * @param[in] work Empty private directory required only for a base archive.
 * @return The assembled tree of entries.
 *
 * Does not follow target symlinks and does not create device nodes.
 */
[[nodiscard]] Tree assemble(const Assembly& spec, const std::filesystem::path& work = {});

} // namespace lightroot::rootfs
