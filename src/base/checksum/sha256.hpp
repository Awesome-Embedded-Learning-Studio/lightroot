#pragma once

#include <filesystem>
#include <string>

namespace lightroot {

/**
 * @file sha256.hpp
 * @brief SHA-256 digest of a file on disk.
 */

/**
 * @brief Computes the SHA-256 digest of the file at @p path.
 *
 * Streams the file in chunks, so files larger than memory hash fine.
 *
 * @param [in] path File to hash; must exist and be readable.
 * @return Lowercase 64-character hex digest.
 * @throws std::system_error when the file cannot be opened or read.
 */
std::string sha256(const std::filesystem::path& path);

} // namespace lightroot
