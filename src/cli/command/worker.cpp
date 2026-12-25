#include "cli/command/worker.hpp"

#include "builder/build.hpp"

#include <filesystem>
#include <stdexcept>
#include <string_view>

namespace lightroot::cli {

std::optional<int> WorkerCommand::tryRun(int argc, const char* const* argv) {
    if (argc <= 1 || std::string_view(argv[1]) != "--worker") {
        return std::nullopt;
    }
    if (argc != 3) {
        throw std::invalid_argument("Invalid worker invocation");
    }
    InstallWorker(std::filesystem::path(argv[2])).run();
    return 0;
}

} // namespace lightroot::cli
