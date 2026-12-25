#pragma once

#include "rootfs/assembly.hpp"

#include <filesystem>

namespace lightroot::rootfs {

/**
 * @file archive.hpp
 * @brief Writing an assembled tree as a plain tar archive.
 */

/**
 * @brief Write the tree as a new, plain tar archive.
 * @param[in] tree The assembled tree to serialize.
 * @param[in] destination Path of the tar file to create.
 *
 * Neither the inputs nor their owners are changed.
 */
void writeArchive(const Tree& tree, const std::filesystem::path& destination);

} // namespace lightroot::rootfs
