#include "image/ext2.hpp"

#include "base/process/command.hpp"

#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <fcntl.h>
#include <limits>
#include <stdexcept>
#include <string>
#include <sys/stat.h>
#include <system_error>
#include <unistd.h>
#include <utility>

namespace lightroot::image {
namespace fs = std::filesystem;
namespace {
[[noreturn]] void fail(const char* action, const fs::path& output) {
    throw fs::filesystem_error(action, output, std::error_code(errno, std::generic_category()));
}

// Only the private temporary name is ever passed to mkfs or unlinked. The
// destination may appear at any point, even while the checker is running.
class TemporaryImage {
public:
    explicit TemporaryImage(const fs::path& output)
        : name_((output.parent_path() / ".lightroot-ext2-XXXXXX").string()),
          fd_(mkostemp(name_.data(), O_CLOEXEC)) {
        if (fd_ < 0) {
            fail("cannot create temporary ext2 image", output);
        }
    }
    TemporaryImage(const TemporaryImage&) = delete;
    TemporaryImage& operator=(const TemporaryImage&) = delete;
    ~TemporaryImage() {
        close(fd_);
        if (!name_.empty()) {
            unlink(name_.c_str());
        }
    }

    [[nodiscard]] int get() const noexcept { return fd_; }
    [[nodiscard]] const std::string& name() const noexcept { return name_; }

    void publish(const fs::path& output) {
        if (renameat2(AT_FDCWD, name_.c_str(), AT_FDCWD, output.c_str(), RENAME_NOREPLACE) < 0) {
            fail("cannot publish ext2 image", output);
        }
        name_.clear();
    }

private:
    std::string name_;
    int fd_;
};

} // namespace

void createExt2(const fs::path& archive, const fs::path& output, const Ext2Options& options,
                const std::function<void(const fs::path&)>& postprocess) {
    if (options.block_size != 0 && options.block_size != 1024 && options.block_size != 2048 &&
        options.block_size != 4096) {
        throw std::invalid_argument("Invalid ext2 block size");
    }
    const auto bytes = static_cast<std::uint64_t>(options.size_mib) * 1024 * 1024;
    const auto block_size = options.block_size == 0 ? 1024U : options.block_size;
    if (bytes == 0 || bytes / block_size > std::numeric_limits<std::uint32_t>::max() ||
        !std::in_range<off_t>(bytes)) {
        throw std::invalid_argument("invalid ext2 size in MiB: " +
                                    std::to_string(options.size_mib));
    }
    if (options.inodes == 0) {
        throw std::invalid_argument("ext2 inode count must be positive");
    }
    if (archive.native().contains('\0') || !fs::is_regular_file(archive) || fs::is_empty(archive)) {
        throw std::invalid_argument("expected a nonempty rootfs tar: " + archive.string());
    }
    if (!output.has_filename() || output.native().contains('\0')) {
        throw std::invalid_argument("invalid ext2 output path");
    }
    const auto destination = fs::absolute(output);
    // e2fsck treats '?' as the start of device options and strips the suffix.
    if (destination.parent_path().native().contains('?')) {
        throw std::invalid_argument("e2fsck cannot check an image in a directory containing '?'");
    }
    if (fs::exists(fs::symlink_status(destination))) {
        throw std::runtime_error("ext2 output already exists: " + output.string());
    }

    TemporaryImage image(destination);
    if (ftruncate(image.get(), static_cast<off_t>(bytes)) < 0) {
        fail("cannot size ext2 image", output);
    }
    Args args{"mkfs.ext2", "-q", "-F", "-N", std::to_string(options.inodes)};
    if (options.block_size != 0) {
        args.insert(args.end(), {"-b", std::to_string(options.block_size)});
    }
    if (!options.features.empty()) {
        args.insert(args.end(), {"-O", options.features});
    }
    args.insert(args.end(), {"-d", fs::absolute(archive).string(), image.name()});
    Command(std::move(args)).run();
    if (postprocess) {
        postprocess(image.name());
        struct stat before{};
        struct stat after{};
        if (fstat(image.get(), &before) != 0 || lstat(image.name().c_str(), &after) != 0 ||
            before.st_dev != after.st_dev || before.st_ino != after.st_ino ||
            std::cmp_not_equal(after.st_size, bytes) || after.st_nlink != 1) {
            throw std::runtime_error("Image hook replaced or resized the volume");
        }
    }
    if (fsync(image.get()) < 0) {
        fail("cannot sync ext2 image", output);
    }
    Command({"e2fsck", "-fn", image.name()}).run();
    image.publish(destination);
}
} // namespace lightroot::image
