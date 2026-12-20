#pragma once

#include "base/checksum/sha256.hpp"
#include "base/fileio/file.hpp"
#include "builder/profile.hpp"
#include "rootfs/validate.hpp"

#include <filesystem>
#include <stdexcept>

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
    [[nodiscard]] int run(const Profile& profile) const {
        const std::filesystem::path& archive = profile.archive;
        const std::filesystem::path& output = profile.output;
        if (!std::filesystem::is_regular_file(archive)) {
            throw std::runtime_error("Rootfs archive not found: " + archive.string());
        }
        if (!std::filesystem::create_directories(output)) {
            throw std::runtime_error("Refusing to overwrite " + output.string());
        }
        auto report = RootfsValidator(profile.name, profile.suite, profile.probe)
                          .validate(archive, output / "packages.tsv");
        report["archive_sha256"] = sha256(archive);
        report["archive_bytes"] = std::filesystem::file_size(archive);
        writeFile(output / "verify.json", report.dump(2) + "\n");
        return report.at("all_pass").get<bool>() ? 0 : 1;
    }
};

} // namespace lightroot::cli
