#pragma once

#include <array>
#include <cerrno>
#include <filesystem>
#include <system_error>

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
constexpr auto devices() {
    return std::array<Device, 8>{
        Device{.name = "console", .major = 5, .minor = 1, .bind = false},
        Device{.name = "full", .major = 1, .minor = 7, .bind = true},
        Device{.name = "null", .major = 1, .minor = 3, .bind = true},
        Device{.name = "ptmx", .major = 5, .minor = 2, .bind = false},
        Device{.name = "random", .major = 1, .minor = 8, .bind = true},
        Device{.name = "tty", .major = 5, .minor = 0, .bind = true},
        Device{.name = "urandom", .major = 1, .minor = 9, .bind = true},
        Device{.name = "zero", .major = 1, .minor = 5, .bind = true},
    };
}

/**
 * @brief Reports a failed mount syscall as an exception.
 *
 * @param [in] result Syscall return value; negative means failure.
 * @param [in] target Mount target named in the error message.
 * @throws std::system_error carrying errno when result is negative.
 */
inline void checked(int result, const std::filesystem::path& target) {
    if (result < 0) {
        throw std::system_error(errno, std::generic_category(), target.string());
    }
}

} // namespace lightroot::mount_detail
