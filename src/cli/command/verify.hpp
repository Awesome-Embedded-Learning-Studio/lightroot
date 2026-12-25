#pragma once

#include "builder/profile.hpp"

namespace lightroot::cli {

/**
 * @file verify.hpp
 * @brief The verify subcommand, which validates a rootfs archive and writes a report.
 */

/**
 * @brief Verify the rootfs archive named by the already-parsed profile's
 * [verify] section; it reads no config of its own.
 */
class VerifyCommand {
public:
    /**
     * @brief Validate the archive, write verify.json enriched with the archive
     * hash and size into the output directory.
     * @param[in] profile The already-parsed profile with the [verify] settings.
     * @return 0 when all checks passed, 1 otherwise.
     * @throws std::runtime_error When the archive is missing or the output
     * directory already exists.
     */
    [[nodiscard]] int run(const Profile& profile) const;
};

} // namespace lightroot::cli
