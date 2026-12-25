#pragma once

#include <string>

namespace lightroot::rootfs {

/**
 * @file debian_target.hpp
 * @brief The pair of names a target distribution uses in APT and in uname.
 */

/**
 * @brief APT uses Debian architecture names while uname and ELF checks use machine names.
 */
struct DebianTarget {
    std::string architecture;
    std::string machine;
};

/**
 * @brief The target used by the current installer, which runs guest programs
 * in a native chroot without emulation.
 *
 * @return The single supported APT target.
 */
const DebianTarget& nativeAptTarget();

} // namespace lightroot::rootfs
