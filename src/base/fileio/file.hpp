#pragma once

#include <filesystem>
#include <string>
#include <string_view>

namespace lightroot {

/**
 * @file file.hpp
 * @brief Whole-file read and write helpers.
 */

/**
 * @brief Writes data to a file, replacing any existing contents.
 *
 * @param [in] path Destination file, created when missing.
 * @param [in] data Bytes to write.
 * @throws std::system_error when the file cannot be opened or written.
 */
void writeFile(const std::filesystem::path& path, std::string_view data);

/**
 * @brief Reads a whole file into a string.
 *
 * @param [in] path File to read.
 * @return The file's full contents.
 * @throws std::system_error when the file cannot be opened or read.
 */
std::string readFile(const std::filesystem::path& path);

} // namespace lightroot
