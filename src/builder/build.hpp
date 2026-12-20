#pragma once

#include "builder/profile.hpp"

#include <filesystem>

namespace lightroot {

/**
 * @file build.hpp
 * @brief Parent-side build driver and the offline installer it launches.
 */

/**
 * @brief One build, parent side: checks the host and the profile, resolves the
 * package plan against an empty status database, downloads into the cache,
 * dispatches the offline installer into a private namespace, verifies the
 * staged archive, and publishes the output directory atomically. The
 * constructor only stores the profile; run() does the work and throws on
 * the first failed step, leaving any staged directory behind for inspecting.
 * The profile travels as parsed: its source TOML text goes to the worker
 * verbatim, so the plan and the install can never disagree about what was
 * built. A profile carrying an archive path is a verify-mode input and is
 * rejected at construction.
 */
class BuildSession {
public:
    /**
     * @brief Stores the profile for a later run(). A verify-mode profile, one
     * carrying an archive path, is rejected here.
     */
    explicit BuildSession(Profile profile);

    BuildSession(const BuildSession&) = delete;
    BuildSession& operator=(const BuildSession&) = delete;

    /**
     * @brief Runs the whole pipeline: host and profile checks, plan resolution
     * and download, worker dispatch, archive verification and publication.
     * Throws on the first failed step, leaving any staged directory behind
     * for inspecting.
     */
    void run();

private:
    /// State passed between run()'s steps that must not leak into this
    /// header (the plan, the scratch workspace). Defined in build.cpp; created fresh on run()'s
    /// stack.
    struct Context;
    void checkHostAndProfile(Context& ctx) const;
    void resolveAndDownload(Context& ctx) const;
    void dispatchWorker(Context& ctx);
    void verifyStage(const Context& ctx) const;
    void publish(const Context& ctx) const;

    Profile profile_;
};

/**
 * @brief The offline installer, run as PID 1 inside the unshare'd namespace
 * that BuildSession launched. Prepares the child environment, replays the
 * saved request (profile, plan, cache, stage), installs the packages into
 * the mounted root, and packs the archive into the stage. Never run directly
 * from a shell; it refuses anything but the namespace it expects.
 */
class InstallWorker {
public:
    /**
     * @brief Stores the work directory holding the request the parent saved.
     */
    explicit InstallWorker(std::filesystem::path work);

    InstallWorker(const InstallWorker&) = delete;
    InstallWorker& operator=(const InstallWorker&) = delete;

    /**
     * @brief Prepares the child environment, loads the request and installs
     * the packages into the mounted root, then packs the archive into the
     * stage.
     */
    void run();

private:
    /// The request's fields, unpacked once by loadRequest() and shared by
    /// the steps around it. Defined in build.cpp.
    struct Context;
    void prepareEnvironment();
    void loadRequest(Context& ctx);
    void installOffline(const Context& ctx) const;

    std::filesystem::path work_;
};

} // namespace lightroot
