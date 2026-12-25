#include "cli/command/verify.hpp"

#include "base/checksum/sha256.hpp"
#include "base/fileio/file.hpp"
#include "rootfs/validate.hpp"

#include <filesystem>
#include <stdexcept>

namespace lightroot::cli {

int VerifyCommand::run(const Profile& profile) const {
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
    report.set("archive_sha256", sha256(archive));
    report.set("archive_bytes", std::filesystem::file_size(archive));
    writeFile(output / "verify.json", report.dump(2) + "\n");
    return report.allPass() ? 0 : 1;
}

} // namespace lightroot::cli
