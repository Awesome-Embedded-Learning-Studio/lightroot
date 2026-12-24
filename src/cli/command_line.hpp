#pragma once

#include "cli/command/verify.hpp"
#include "cli/command/worker.hpp"

#include "base/fileio/file.hpp"
#include "builder/assembly.hpp"
#include "builder/build.hpp"
#include "builder/profile.hpp"

#include <filesystem>
#include <iostream>
#include <stdexcept>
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

        constexpr auto USAGE = "Usage: lightroot [--output DIR] [--sdk] PROFILE\n";
        const std::string_view first = argc > 1 ? argv[1] : "";
        if (argc <= 1 || (argc == 2 && (first == "-h" || first == "--help"))) {
            std::cout << USAGE
                      << "Example: lightroot config/ubuntu/noble.toml\n"
                         "For assembly, --output selects a fresh output directory.\n"
                         "For native cross builds, --sdk also publishes sdk/ and sdk.tar.gz.\n"
                         "Use [assemble] for local layers, [native] to build packages, or [verify] "
                         "for a distribution archive.\n"
                         "Only use trusted profiles: recipes and hooks execute as your user.\n"
                         "Relative paths use the working directory. Run without sudo.\n";
            return 0;
        }
        bool sdk = false;
        std::filesystem::path output;
        int pos = 1;
        for (; pos < argc; ++pos) {
            const std::string_view arg = argv[pos];
            if (arg == "--sdk" && !sdk) {
                sdk = true;
            } else if (arg == "--output" && output.empty()) {
                if (++pos == argc || !*argv[pos] || std::string_view(argv[pos]).starts_with('-')) {
                    throw std::invalid_argument("Expected a directory after --output");
                }
                output = std::filesystem::absolute(argv[pos]);
                while (output != output.root_path() &&
                       (output.filename().empty() || output.filename() == ".")) {
                    output = output.parent_path();
                }
            } else {
                break;
            }
        }
        if (argc - pos != 1) {
            std::cerr << "Expected one profile, got " << argc - pos << " arguments.\n" << USAGE;
            return 1;
        }
        const std::string_view path = argv[pos];
        if (path.starts_with('-') || !std::filesystem::is_regular_file(path)) {
            std::cerr << "Expected a profile file: " << path << '\n' << USAGE;
            return 1;
        }

        auto task = parseTask(readFile(path));
        if (auto* assembly = std::get_if<AssemblyProfile>(&task)) {
            if (!output.empty()) {
                assembly->output = output;
            }
            if (sdk) {
                if (!assembly->native || !assembly->native->toolchain) {
                    throw std::invalid_argument("--sdk requires a native toolchain");
                }
                assembly->native->export_sdk = true;
                assembly->native->sdk_archive = true;
            }
            runAssembly(*assembly);
            return 0;
        }
        if (sdk || !output.empty()) {
            throw std::invalid_argument("--sdk and --output require an assembly profile");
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
