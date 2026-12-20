#pragma once

#include <filesystem>
#include <map>
#include <string>
#include <sys/types.h>
#include <vector>

namespace lightroot {

using Args = std::vector<std::string>;
using Env = std::map<std::string, std::string>;

/**
 * @file command.hpp
 * @brief Direct argv execution of child programs.
 */

/**
 * @brief Where a command runs and how much environment it gets.
 */
struct Execution {
    std::filesystem::path directory;
    bool clean = false;
};

/**
 * @brief Direct argv execution of one program.
 *
 * Clean mode starts with an empty environment and no interactive input.
 * Otherwise the child inherits the parent's environment.
 */
class Command {
public:
    /**
     * @brief Builds a command from argv, extra environment entries, and an
     * execution mode.
     *
     * @param [in] args Program name followed by its arguments.
     * @param [in] extra Extra environment entries layered on the child's
     * environment.
     * @param [in] execution Working directory and clean-mode switch.
     * @throws std::invalid_argument when args is empty: there would be no
     * program name for execvp.
     */
    explicit Command(Args args, Env extra = {}, Execution execution = {});

    /**
     * @brief Runs the program with output left on this process's stdout.
     *
     * @throws On a nonzero exit status of the child.
     */
    void run() const;

    /**
     * @brief Runs the program with stdout redirected to a temporary file.
     *
     * @return What the program wrote to stdout.
     * @throws On a nonzero exit status of the child.
     */
    [[nodiscard]] std::string capture() const;

    /**
     * @brief Runs this command with its stdout piped into consumer's stdin.
     *
     * Both children are reaped before the call returns, and a nonzero exit
     * from either throws (the consumer is reported first, as the one whose
     * error explains the pipeline's outcome).
     *
     * @param [in] consumer Command receiving this command's stdout.
     * @throws On a nonzero exit status of either child.
     */
    void pipeTo(const Command& consumer) const;

private:
    /**
     * @brief Forks and execs this command with the given descriptors, when
     * present, taking over its stdin and stdout.
     *
     * @param [in] input Descriptor the child reads stdin from.
     * @param [in] output Descriptor the child writes stdout to.
     * @return The child's pid.
     */
    [[nodiscard]] pid_t start(int input, int output) const;

    Args args_;
    Env extra_;
    Execution execution_;
};

} // namespace lightroot
