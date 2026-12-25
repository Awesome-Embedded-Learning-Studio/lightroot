#include "base/linux/mount_detail.hpp"

#include <cerrno>
#include <system_error>

namespace lightroot::mount_detail {

std::array<Device, 8> devices() {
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

void checked(int result, const std::filesystem::path& target) {
    if (result < 0) {
        throw std::system_error(errno, std::generic_category(), target.string());
    }
}

} // namespace lightroot::mount_detail
