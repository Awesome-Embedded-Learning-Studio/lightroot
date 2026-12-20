#include "cli/command_line.hpp"

#include <exception>

#include <spdlog/sinks/stdout_color_sinks.h>
#include <spdlog/spdlog.h>

int main(int argc,
         char** argv) // NOLINT(misc-const-correctness) - the C runtime passes mutable argv
    try {
    spdlog::set_default_logger(spdlog::stderr_color_mt("lightroot"));
    spdlog::set_pattern("%H:%M:%S [%^%l%$] %v");
    return lightroot::cli::CommandLine{}.run(argc, argv);
} catch (const std::exception& e) {
    spdlog::error("{}", e.what());
    return 1;
}
