#pragma once

#include <optional>

namespace lightroot::cli {

/**
 * @file worker.hpp
 * @brief The internal --worker entry used by the installer step.
 */

/**
 * @brief The internal --worker entry for the installer step: exactly one path
 * after --worker, never listed in the help output. Everything else is not
 * a worker invocation and leaves the decision to the caller.
 */
class WorkerCommand {
public:
    /**
     * @brief Handle the invocation when argv[1] is --worker, otherwise decline.
     * @param[in] argc Argument count, including the program name.
     * @param[in] argv Argument values, including the program name.
     * @return The process exit code on a worker invocation, nothing otherwise.
     * @throws std::invalid_argument When --worker appears without exactly one path.
     */
    [[nodiscard]] static std::optional<int> tryRun(int argc, const char* const* argv);
};

} // namespace lightroot::cli
