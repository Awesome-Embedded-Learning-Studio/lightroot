#pragma once

#include "cli/command/verify.hpp"
#include "cli/command/worker.hpp"

#include "base/fileio/file.hpp"
#include "builder/assembly.hpp"
#include "builder/build.hpp"
#include "builder/profile.hpp"

#include <filesystem>
#include <iostream>
#include <string_view>
#include <utility>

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
    [[nodiscard]] int run(int argc, const char* const* argv) const {
        if (auto code = WorkerCommand::tryRun(argc, argv)) {
            return *code;
        }

        constexpr auto USAGE = "Usage: lightroot PROFILE\n";
        const std::string_view path = argc > 1 ? argv[1] : "";
        if (argc <= 1 || (argc == 2 && (path == "-h" || path == "--help"))) {
            std::cout << USAGE
                      << "Example: lightroot config/ubuntu/noble.toml\n"
                         "Use [assemble] for local layers, [native] to build packages, or [verify] "
                         "for a distribution archive.\n"
                         "Only use trusted profiles: recipes and hooks execute as your user.\n"
                         "Relative paths use the working directory. Run without sudo.\n";
            return 0;
        }
        if (argc != 2) {
            std::cerr << "Expected one profile, got " << argc - 1 << " arguments.\n" << USAGE;
            return 1;
        }
        if (path.starts_with('-') || !std::filesystem::is_regular_file(path)) {
            std::cerr << "Expected a profile file: " << path << '\n' << USAGE;
            return 1;
        }

        auto task = parseTask(readFile(path));
        if (const auto* assembly = std::get_if<AssemblyProfile>(&task)) {
            runAssembly(*assembly);
            return 0;
        }
        auto& profile = std::get<Profile>(task);
        if (!profile.archive.empty()) {
            return VerifyCommand{}.run(profile);
        }
        BuildSession(std::move(profile)).run();
        return 0;
    }
};

} // namespace lightroot::cli
