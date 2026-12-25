#pragma once

#include <cstddef>
#include <filesystem>
#include <string>
#include <string_view>

namespace lightroot {

/**
 * @file file.hpp
 * @brief Whole-file read and write helpers.
 */

/**
 * @brief The chunk size every whole-file read, write, hash and archive copy uses.
 */
constexpr std::size_t IO_BUFFER_SIZE = 64 * 1024;

/**
 * @brief Writes data to a file, replacing any existing contents.
 *
 * @param [in] path Destination file, created when missing.
 * @param [in] data Bytes to write.
 * @throws std::system_error when the file cannot be opened or written.
 */
void writeFile(const std::filesystem::path& path, std::string_view data);

/**
 * @brief Writes data to a new file, refusing to touch an existing one.
 *
 * @param [in] path Destination file, which must not exist yet.
 * @param [in] data Bytes to write.
 * The file is created like writeFile leaves it, subject to the process umask.
 * @throws std::system_error when the file exists or cannot be created.
 * @throws std::runtime_error when the data cannot be written in full.
 */
void writeFileNew(const std::filesystem::path& path, std::string_view data);

/**
 * @brief Reads a whole file into a string.
 *
 * @param [in] path File to read.
 * @return The file's full contents.
 * @throws std::system_error when the file cannot be opened or read.
 */
std::string readFile(const std::filesystem::path& path);

} // namespace lightroot
