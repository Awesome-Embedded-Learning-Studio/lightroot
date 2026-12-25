#pragma once

#include "rootfs/assembly.hpp"
#include "rootfs/debian_target.hpp"
#include "rootfs/elf.hpp"
#include "rootfs/report.hpp"

#include <filesystem>
#include <string>
#include <vector>

namespace lightroot {

/**
 * @file validate.hpp
 * @brief Checks a rootfs archive against the planned tree and ELF expectations.
 */

/**
 * @brief Reopen the archive, verify metadata against the planned tree and resolve
 * selected regular files, ELF programs and dependencies entirely within the guest.
 * @param[in] archive Path of the rootfs tar archive to check.
 * @param[in] tree The planned tree the archive is expected to contain.
 * @param[in] required Guest paths that must exist in the archive.
 * @param[in] elf The ELF checks to run inside the guest.
 * @return A report with one entry per check.
 * @throws std::runtime_error On a metadata mismatch, a missing file or an
 * ELF image that cannot be parsed.
 */
[[nodiscard]] ValidationReport validateAssembly(const std::filesystem::path& archive,
                                                const rootfs::Tree& tree,
                                                const std::vector<std::filesystem::path>& required,
                                                const rootfs::ElfChecks& elf);

/**
 * @brief Validates a rootfs tar archive against an expected distribution and suite.
 *
 * The expectations are held by value at construction; every validate() call
 * opens the archive fresh, writes the dpkg inventory for that archive and
 * returns the same report shape, so one validator can check many archives
 * and each run stays independent of the others.
 */
class RootfsValidator {
public:
    /**
     * @brief Store the expectations for later validate() calls.
     * @param[in] distro Expected distribution name.
     * @param[in] suite Expected distribution suite.
     * @param[in] probe Optional probe naming an installed package and its
     * /usr/bin program.
     * @param[in] target Mapping between Debian architecture and uname machine names.
     */
    RootfsValidator(std::string distro, std::string suite, std::string probe = {},
                    rootfs::DebianTarget target = rootfs::nativeAptTarget());

    /**
     * @brief Open the rootfs tar at archive, run every check and write the
     * installed-package inventory as TSV to inventory.
     *
     * Value comparisons land in the report with all_pass set to false. A
     * missing file or an ELF image that cannot be parsed throws instead,
     * because the remaining checks depend on it.
     *
     * @param[in] archive Path of the rootfs tar archive to check.
     * @param[in] inventory Path of the TSV file to write.
     * @return A report carrying all_pass plus one entry per check.
     * @throws std::runtime_error On an unusable archive.
     */
    [[nodiscard]] ValidationReport validate(const std::filesystem::path& archive,
                                            const std::filesystem::path& inventory) const;

private:
    std::string distro_;
    std::string suite_;
    std::string probe_;
    rootfs::DebianTarget target_;
};

} // namespace lightroot
