#include "rootfs/debian_target.hpp"

namespace lightroot::rootfs {

const DebianTarget& nativeAptTarget() {
    static const DebianTarget TARGET{.architecture = "amd64", .machine = "x86_64"};
    return TARGET;
}

} // namespace lightroot::rootfs
