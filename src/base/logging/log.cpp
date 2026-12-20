#include "base/logging/log.hpp"

#include <spdlog/spdlog.h>

namespace lightroot {

void log(std::string_view component, std::string_view text) {
    spdlog::info("[{}] {}", component, text);
}
} // namespace lightroot
