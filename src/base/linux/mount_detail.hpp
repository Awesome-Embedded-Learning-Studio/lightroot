#pragma once

#include <array>
#include <filesystem>

namespace lightroot::mount_detail {

/**
 * @file mount_detail.hpp
 * @brief Character device table and mount error helper for worker roots.
 */

/**
 * @brief A character device to expose inside the worker root.
 *
 * bind selects between a bind mount of the host node (true) and a
 * tar-only declaration (false).
 */
struct Device {
    const char* name;
    int major, minor;
    bool bind;
};

/**
 * @brief Lists the character devices every worker root exposes.
 *
 * @return The device table, in mount order.
 */
std::array<Device, 8> devices();

/**
 * @brief Reports a failed mount syscall as an exception.
 *
 * @param [in] result Syscall return value; negative means failure.
 * @param [in] target Mount target named in the error message.
 * @throws std::system_error carrying errno when result is negative.
 */
void checked(int result, const std::filesystem::path& target);

} // namespace lightroot::mount_detail
