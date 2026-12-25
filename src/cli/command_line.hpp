#pragma once

#include "cli/command/verify.hpp"
#include "cli/command/worker.hpp"

namespace lightroot::cli {

/**
 * @file command_line.hpp
 * @brief Entry point that parses the profile argument and dispatches to the
 * matching command.
 */

/**
 * @brief Parse the command line, dispatch worker and verify invocations and run
 * the build or assembly described by the profile.
 */
class CommandLine {
public:
    /**
     * @brief Handle one process invocation.
     * @param[in] argc Argument count, including the program name.
     * @param[in] argv Argument values, including the program name.
     * @return The process exit code: 0 on success, nonzero on a usage error.
     */
    [[nodiscard]] int run(int argc, const char* const* argv) const;
};

} // namespace lightroot::cli
