#pragma once

#include "base/process/command.hpp"

namespace lightroot {

/**
 * @file hook.hpp
 * @brief Trusted build-hook scripts run over artifacts.
 */

/**
 * @brief An explicitly selected, trusted script.
 *
 * The last argument is the artifact to process.
 */
struct Hook {
    std::filesystem::path script;
    Args interpreter;
    Env inputs;

    /**
     * @brief Runs the script over one artifact.
     *
     * @param [in] artifact File the script processes; passed as the last
     * argument.
     * @param [in] work Directory the script runs in.
     * @param [in] architecture Target architecture passed to the script.
     */
    void run(const std::filesystem::path& artifact, const std::filesystem::path& work,
             const std::string& architecture) const;
};

/**
 * @brief Builds the environment a hook script runs under.
 *
 * @param [in] work Directory the script runs in.
 * @param [in] architecture Target architecture of the build.
 * @return The environment variables for the script.
 */
[[nodiscard]] Env buildEnvironment(const std::filesystem::path& work,
                                   const std::string& architecture);

} // namespace lightroot
