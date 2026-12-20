#include "base/linux/root_filesystem.hpp"

#include "base/linux/mount_detail.hpp"
#include "base/process/command.hpp"

#include <archive.h>
#include <archive_entry.h>
#include <memory>
#include <stdexcept>
#include <string>
#include <sys/mount.h>
#include <unistd.h>
#include <utility>

namespace lightroot {

namespace fs = std::filesystem;

namespace {

void checkArchive(archive* out, int rc) {
    if (rc != ARCHIVE_OK) {
        const char* message = archive_error_string(out);
        throw std::runtime_error((message != nullptr) ? message : "Cannot write device tar");
    }
}

// User namespaces cannot create real device nodes. Record them as tar entries instead.
void deviceTar(const fs::path& path) {
    std::unique_ptr<archive, decltype(&archive_write_free)> const writer(archive_write_new(),
                                                                         archive_write_free);
    auto* out = writer.get();
    if (out == nullptr) {
        throw std::bad_alloc();
    }
    checkArchive(out, archive_write_set_format_ustar(out));
    checkArchive(out, archive_write_open_filename(out, path.c_str()));
    for (auto const device : mount_detail::devices()) {
        std::unique_ptr<archive_entry, decltype(&archive_entry_free)> const entry(
            archive_entry_new(), archive_entry_free);
        if (!entry) {
            throw std::bad_alloc();
        }
        archive_entry_copy_pathname(entry.get(), (std::string("./dev/") + device.name).c_str());
        archive_entry_set_mode(entry.get(), AE_IFCHR | 0666U);
        archive_entry_set_rdevmajor(entry.get(), device.major);
        archive_entry_set_rdevminor(entry.get(), device.minor);
        archive_entry_set_size(entry.get(), 0);
        checkArchive(out, archive_write_header(out, entry.get()));
    }
    checkArchive(out, archive_write_close(out));
}

} // namespace

RootFilesystem::RootFilesystem(fs::path path) : path_(std::move(path)) {}

RootFilesystem::~RootFilesystem() {
    release();
}

void RootFilesystem::mount() {
    // Call only inside a private mount namespace: the tmpfs dies with its worker.
    if (getpid() != 1 || geteuid() != 0) {
        throw std::runtime_error("Expected isolated worker");
    }
    if (!fs::create_directory(path_)) {
        throw std::runtime_error("Root directory already exists");
    }
    mount_detail::checked(::mount("tmpfs", path_.c_str(), "tmpfs", MS_NODEV, "mode=0755"), path_);
    mounted_ = true;
}

void RootFilesystem::release() noexcept {
    if (mounted_) {
        umount2(path_.c_str(), MNT_DETACH);
        mounted_ = false;
    }
}

void RootFilesystem::pack(const fs::path& archive) const {
    if (!mounted_) {
        throw std::runtime_error("Root is not mounted");
    }
    auto const nodes = path_.parent_path() / "devices.tar";
    deviceTar(nodes);
    Command({"tar", "--numeric-owner", "--xattrs", "--sort=name",
             "--pax-option=delete=atime,delete=ctime,delete=mtime", "-C", path_, "-cf", archive,
             "."})
        .run();
    Command({"tar", "--concatenate", "--file", archive, nodes}).run();
}

} // namespace lightroot
