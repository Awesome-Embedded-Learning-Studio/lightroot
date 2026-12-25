#pragma once

#include "builder/assembly.hpp"

#include <toml++/toml.hpp>

namespace lightroot::profile_detail {

/**
 * @file profile_detail.hpp
 * @brief Internal helpers shared by the profile parsers; not a public
 * interface.
 */

/**
 * @brief Rejects a TOML table that carries keys outside the rule's known
 * set.
 * @param [in] table The parsed table to audit.
 * @param [in] rule The section name used in the error message.
 */
void knownKeys(const toml::table& table, std::string_view rule);

/**
 * @brief Reads a path-valued key and resolves it against the document's
 * directory.
 * @param [in] table The table holding the key.
 * @param [in] key The key to read.
 * @param [in] section The section name used in the error message.
 * @return The resolved absolute path.
 */
[[nodiscard]] std::filesystem::path resolvedPath(const toml::table& table, std::string_view key,
                                                 std::string_view section);

/**
 * @brief Parses the [assemble] domain into an AssemblyProfile.
 * @param [in] doc The whole parsed document.
 * @return The parsed assembly profile.
 */
[[nodiscard]] AssemblyProfile parseAssembly(const toml::table& doc);

/**
 * @brief Fetches the sub-table stored under a key.
 * @param [in] node The node holding the table.
 * @param [in] key The key to read.
 * @return The sub-table.
 */
[[nodiscard]] const toml::table& table(const toml::node& node, std::string_view key);

/**
 * @brief Fetches the array stored under a key of a table.
 * @param [in] doc The table holding the key.
 * @param [in] key The key to read.
 * @return The array.
 */
[[nodiscard]] const toml::array& items(const toml::table& doc, std::string_view key);

/**
 * @brief Reads a string-valued key from a node.
 * @param [in] node The node holding the key.
 * @param [in] key The key to read.
 * @return The string value.
 */
[[nodiscard]] std::string text(const toml::node& node, std::string_view key);

/**
 * @brief Reads a required string-valued key from a table.
 * @param [in] doc The table holding the key.
 * @param [in] key The key to read.
 * @return The string value.
 */
[[nodiscard]] std::string field(const toml::table& doc, std::string_view key);

/**
 * @brief Reads an optional boolean key, false when the key is absent.
 * @param [in] doc The table holding the key.
 * @param [in] key The key to read.
 * @return The value, or false when the key is absent.
 */
[[nodiscard]] bool flag(const toml::table& doc, std::string_view key);

/**
 * @brief Reads an optional unsigned integer key.
 * @param [in] doc The table holding the key.
 * @param [in] key The key to read.
 * @return The value, or an empty optional when the key is absent.
 */
[[nodiscard]] std::optional<unsigned> optionalNumber(const toml::table& doc, std::string_view key);

/**
 * @brief Parses the [native] domain into a NativeProfile.
 * @param [in] doc The whole parsed document.
 * @param [in] output The image output path the native layers extend.
 * @param [in] architecture The target architecture.
 * @return The parsed native profile.
 */
[[nodiscard]] NativeProfile parseNative(const toml::table& doc, const std::filesystem::path& output,
                                        const std::string& architecture);

/**
 * @brief Parses a hook table into a Hook.
 * @param [in] doc The table holding the hook definition.
 * @return The parsed hook.
 */
[[nodiscard]] Hook parseHook(const toml::table& doc);

} // namespace lightroot::profile_detail
