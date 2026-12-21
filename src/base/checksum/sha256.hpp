#pragma once

#include <filesystem>
#include <string>
#include <string_view>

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

/**
 * @brief Compute the SHA-256 of an in-memory byte sequence.
 * @param[in] data Serialized fingerprint data.
 * @return Lowercase SHA-256 digest.
 */
std::string sha256Bytes(std::string_view data);

} // namespace lightroot
