#include "base/linux/device_mounts.hpp"

#include "base/fileio/file.hpp"
#include "base/linux/mount_detail.hpp"

#include <iterator>
#include <string>
#include <sys/mount.h>
#include <sys/stat.h>
#include <unistd.h>
#include <utility>

namespace lightroot {

namespace fs = std::filesystem;

DeviceMounts::DeviceMounts(const fs::path& root) {
    try {
        for (const auto* dir : {"dev/pts", "dev/shm", "proc", "sys", "run", "tmp"}) {
            fs::create_directories(root / dir);
        }
        mount_detail::checked(chmod((root / "tmp").c_str(), 01777), root / "tmp");
        fs::create_symlink("/proc/self/fd", root / "dev/fd");
        int fd = 0;
        for (const auto* link : {"stdin", "stdout", "stderr"}) {
            fs::create_symlink("/proc/self/fd/" + std::to_string(fd++), root / "dev" / link);
        }

        mounted_.reserve(std::size(mount_detail::devices()) + 1);
        for (auto const device : mount_detail::devices()) {
            if (!device.bind) {
                continue;
            }
            auto path = root / "dev" / device.name;
            writeFile(path, "");
            mount_detail::checked(mount((fs::path("/dev") / device.name).c_str(), path.c_str(),
                                        nullptr, MS_BIND, nullptr),
                                  path);
            mounted_.push_back(std::move(path));
        }
        auto proc = root / "proc";
        mount_detail::checked(
            mount("proc", proc.c_str(), "proc", MS_NODEV | MS_NOSUID | MS_NOEXEC, nullptr), proc);
        mounted_.push_back(std::move(proc));
    } catch (...) {
        // A failed constructor never runs the destructor, so release the
        // mounts made so far here. Detach quietly and let the original
        // error travel: this cleanup must not mask it.
        detachAll();
        throw;
    }
}

void DeviceMounts::detachAll() noexcept {
    while (!mounted_.empty()) {
        umount2(mounted_.back().c_str(), MNT_DETACH);
        mounted_.pop_back();
    }
}

DeviceMounts::~DeviceMounts() {
    // The private namespace also disappears when the worker exits on error.
    detachAll();
}

void DeviceMounts::unmount() {
    while (!mounted_.empty()) {
        auto const path = mounted_.back();
        mount_detail::checked(umount(path.c_str()), path);
        mounted_.pop_back();
        if (path.filename() != "proc") {
            fs::remove(path);
        }
    }
}

} // namespace lightroot
