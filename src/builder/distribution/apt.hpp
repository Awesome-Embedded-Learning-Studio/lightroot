#pragma once

#include "base/process/command.hpp"
#include "builder/profile.hpp"

#include <filesystem>
#include <nlohmann/json.hpp>

namespace lightroot::apt {
namespace fs = std::filesystem;
using nlohmann::json;

/**
 * @file apt.hpp
 * @brief The Debian/Ubuntu distribution backend built around a private APT
 * tree.
 */

/**
 * @brief The Debian/Ubuntu distribution backend: builds a private APT tree,
 *        solves the package set once per profile and replays that plan into a
 *        target root.
 *
 * The backend holds the profile and its private work tree; every command runs
 * against that pair, so callers only pass the target root and the plan a
 * previous call produced. checkInventory is the one step that reads no
 * backend state, so it stays static.
 */
class Backend {
public:
    /**
     * @brief Stores the profile and the private work tree every command runs
     * against.
     * @return The constructed backend, not yet resolved.
     */
    Backend(Profile profile, fs::path work);

    /**
     * @brief Resolves the package set against the mirror: prepares the
     * private APT tree under work_, verifies the signature through apt-get
     * update, solves the essential and full sets and rejects any
     * disagreement between them.
     * @return The download and install plan as JSON.
     */
    [[nodiscard]] json plan();

    /**
     * @brief Copies the planned archives from cache into the empty root and
     * unpacks the essential set with dpkg-deb, so /bin/sh and dpkg exist
     * before any maintainer script runs.
     * @param [in] root The empty target root.
     * @param [in] cache The archive cache filled by plan().
     * @param [in] plan The plan a previous plan() call produced.
     */
    void extract(const fs::path& root, const fs::path& cache, const json& plan) const;

    /**
     * @brief Replays the plan inside the target root: seeds dpkg, bootstraps
     * the essential set, lets apt-get finish the install offline and trims
     * the caches the image should not carry.
     * @param [in] root The extracted target root.
     * @param [in] plan The plan a previous plan() call produced.
     */
    void install(const fs::path& root, const json& plan) const;

    /**
     * @brief Compares a target's installed-package inventory against the
     * plan.
     * @param [in] tsv The installed-package inventory to audit.
     * @param [in] plan The plan a previous plan() call produced.
     */
    static void checkInventory(const fs::path& tsv, const json& plan);

private:
    /** @brief The sources.list line this profile installs from.
     * @return The source line. */
    [[nodiscard]] std::string source() const;

    /** @brief The environment that pins every apt call to the private tree.
     * @return The environment variables. */
    [[nodiscard]] Env aptEnv() const;

    /** @brief Appends the essential anchor and the profile's include list to
     * a command line.
     * @param [in,out] cmd The command line to extend. */
    void addTargets(Args& cmd) const;

    /** @brief Asks apt-get --print-uris for the download set; when
     * initial_order is given, APT's own resolution order is recorded there.
     * @param [out] initial_order Where APT's own resolution order is
     * recorded, may be null.
     * @return The download set as JSON. */
    [[nodiscard]] json solve(Args* initial_order) const;

    /** @brief Lays out the private APT tree under work_: its own config,
     * sources and dpkg state, so every apt call sees only this profile's
     * world.
     * @param [in] source_line The sources.list line to install from. */
    void prepareTree(const std::string& source_line) const;

    /** @brief Refreshes the indexes inside the private tree with signature
     * checking on.
     * @return The one InRelease file the single mirror produced. */
    [[nodiscard]] fs::path updateIndex() const;

    /** @brief Streams each essential package's tarball through its own tar
     * into the root.
     * @param [in] root The empty target root.
     * @param [in] archives The archive cache directory.
     * @param [in] plan The plan a previous plan() call produced. */
    void unpackEssential(const fs::path& root, const fs::path& archives, const json& plan) const;

    /** @brief Writes dpkg's minimal state and the service policy stub into
     * the target.
     * @param [in] root The target root.
     * @param [in] dpkg The dpkg state directory. */
    void prepareTarget(const fs::path& root, const fs::path& dpkg) const;

    /** @brief Installs the essential set with dpkg --force-depends inside
     * the chroot.
     * @param [in] root The prepared target root.
     * @param [in] plan The plan a previous plan() call produced. */
    void bootstrapEssential(const fs::path& root, const json& plan) const;

    /** @brief Runs the offline apt-get install against the staged archive
     * cache.
     * @param [in] root The prepared target root.
     * @param [in] dpkg The dpkg state directory. */
    void runInstall(const fs::path& root, const fs::path& dpkg) const;

    /** @brief Audits the finished root and removes the caches a clean image
     * drops.
     * @param [in] root The finished target root. */
    void finalizeTarget(const fs::path& root) const;

    Profile profile_;
    fs::path work_;
};

} // namespace lightroot::apt
