#pragma once

#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

namespace lightroot {

/**
 * @file profile.hpp
 * @brief The parsed build-profile TOML document.
 */

/**
 * @brief One parsed profile TOML: the distribution identity (name, suite,
 * mirror, the archive keyring they imply) plus the package list and the trim
 * flags. All validation happens in parse(); a returned Profile is ready to
 * use.
 */
struct Profile {
    std::string name, suite, architecture, mirror, key_package, keyring;
    std::vector<std::string> include;
    /** @brief Optional included package with a matching
     * /usr/bin/<name> --version command. */
    std::string probe;
    bool no_man = false;
    /** @brief The full profile TOML text this Profile was parsed from, kept
     * so a worker can re-parse the same document without receiving the
     * file. */
    std::string source;
    /** @brief Where the image tree is written. Empty archive means a build;
     * a non-empty archive means a verification and cache stays empty. */
    std::filesystem::path output, cache, archive;

    /**
     * @brief Parses profile TOML text.
     * @param [in] source The profile TOML text.
     * @return The parsed profile, fully validated.
     * @throws std::invalid_argument With a message naming the offending key
     * when anything is missing, unknown or malformed.
     */
    [[nodiscard]] static Profile parse(std::string_view source);
};

} // namespace lightroot
