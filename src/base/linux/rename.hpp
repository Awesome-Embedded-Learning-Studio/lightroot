#pragma once

#include <filesystem>

namespace lightroot {

/**
 * @file rename.hpp
 * @brief Atomic renames that never replace an existing path or that swap two.
 */

/**
 * @brief Renames a path without replacing an existing one.
 *
 * The call fails when the destination exists, so a concurrently created file
 * or directory survives.
 *
 * @param [in] from The path to move.
 * @param [in] to The new path.
 * @throws std::system_error naming the destination when renameat2(2) fails.
 */
void renameNoReplace(const std::filesystem::path& from, const std::filesystem::path& to);

/**
 * @brief Exchanges two paths atomically.
 *
 * @param [in] from One path.
 * @param [in] to The other path.
 * @throws std::system_error naming the destination when renameat2(2) fails.
 */
void renameExchange(const std::filesystem::path& from, const std::filesystem::path& to);

} // namespace lightroot
