#pragma once

#include <cstdint>
#include <filesystem>
#include <functional>
#include <string>

namespace lightroot::image {

/**
 * @file ext2.hpp
 * @brief Generation of a bare ext2 image from a rootfs tar archive.
 */

/**
 * @brief Options for the ext2 image, corresponding to the TOML [ext2] section.
 */
struct Ext2Options {
    std::uint32_t size_mib;
    std::uint32_t inodes;         // Requested count; mkfs.ext2 may round up for block groups.
    std::uint32_t block_size = 0; // Zero lets mkfs choose.
    std::string features;
};

/**
 * @brief Build a bare ext2 image from a trusted rootfs tar in a private output
 * directory.
 * @param[in] archive Path of the rootfs tar to copy into the image.
 * @param[in] output Directory that receives the published image.
 * @param[in] options Image size, inode count, block size and feature list.
 * @param[in] postprocess Optional callback invoked on the image before it is published.
 *
 * Publish only a checked image, never replacing an existing entry.
 */
void createExt2(const std::filesystem::path& archive, const std::filesystem::path& output,
                const Ext2Options& options,
                const std::function<void(const std::filesystem::path&)>& postprocess = {});

} // namespace lightroot::image
