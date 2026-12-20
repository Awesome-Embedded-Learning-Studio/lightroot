#pragma once

#include <string_view>

namespace lightroot {

/**
 * @file log.hpp
 * @brief Component-tagged log line helper.
 */

/**
 * @brief Writes one log line tagged with a component name.
 *
 * @param [in] component Short name of the subsystem writing the line.
 * @param [in] text Message text of the line.
 */
void log(std::string_view component, std::string_view text);

} // namespace lightroot
