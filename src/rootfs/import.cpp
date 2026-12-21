#include "rootfs/assembly.hpp"

#include <algorithm>
#include <archive.h>
#include <archive_entry.h>
#include <array>
#include <cerrno>
#include <fcntl.h>
#include <limits>
#include <memory>
#include <stdexcept>
#include <string>
#include <string_view>
#include <system_error>
#include <unistd.h>

namespace lightroot::rootfs {
namespace {
namespace fs = std::filesystem;

class RegularFile {
public:
    RegularFile(const fs::path& path, int flags)
        : fd_(open(path.c_str(), flags | O_NOFOLLOW | O_CLOEXEC | O_NONBLOCK, 0600)) {
        if (fd_ < 0) {
            throw std::system_error(errno, std::generic_category(), path.string());
        }
    }
    RegularFile(const RegularFile&) = delete;
    RegularFile& operator=(const RegularFile&) = delete;
    ~RegularFile() { close(fd_); }
    [[nodiscard]] int fd() const { return fd_; }
    [[nodiscard]] off_t size() const {
        struct stat status{};
        if (fstat(fd_, &status) != 0 || !S_ISREG(status.st_mode)) {
            throw std::runtime_error("Expected a regular file for base archive import");
        }
        return status.st_size;
    }

private:
    int fd_;
};

fs::path guestPath(archive_entry* header) {
    const char* raw = archive_entry_pathname(header);
    if (!raw || !*raw) {
        throw std::runtime_error("Missing base archive pathname");
    }
    std::string_view name(raw);
    const bool directory = archive_entry_filetype(header) == AE_IFDIR;
    if (directory && (name == "." || name == "./")) {
        return "/";
    }
    if (name.starts_with("./")) {
        name.remove_prefix(2);
    }
    if (directory && name.ends_with('/')) {
        name.remove_suffix(1);
    }
    const fs::path relative(name);
    if (name.empty() || name.size() >= 4096 || relative.is_absolute() || !relative.has_filename() ||
        *relative.begin() == ".." || name == "." || relative.lexically_normal().native() != name) {
        throw std::runtime_error("Unsafe base archive pathname: " + std::string(raw));
    }
    return fs::path("/") / relative;
}

std::uint32_t guestId(la_int64_t id) {
    if (id < 0 || id >= std::numeric_limits<std::uint32_t>::max()) {
        throw std::runtime_error("Invalid base archive UID or GID");
    }
    return static_cast<std::uint32_t>(id);
}

// Libarchive accepts a tar ending at a block boundary even without an end marker.
// Require both zero blocks and reject any hidden second archive after the marker.
void checkTrailer(const RegularFile& input, off_t end) {
    constexpr off_t BLOCK = 512;
    const auto size = input.size();
    if (size % BLOCK != 0 || size - end < 2 * BLOCK) {
        throw std::runtime_error("Truncated base archive trailer");
    }
    std::array<char, 16384> bytes;
    while (end < size) {
        const auto n = pread(input.fd(), bytes.data(), bytes.size(), end);
        if (n < 0 && errno == EINTR) {
            continue;
        }
        if (n <= 0 ||
            std::any_of(bytes.begin(), bytes.begin() + n, [](char c) { return c != 0; })) {
            throw std::runtime_error("Invalid base archive trailer");
        }
        end += n;
    }
}
} // namespace

Tree importArchive(const fs::path& path, const fs::path& work) {
    if (work.empty() || !fs::is_directory(fs::symlink_status(work)) || !fs::is_empty(work)) {
        throw std::invalid_argument("Base archive needs an empty work directory");
    }
    const RegularFile input(path, O_RDONLY);
    const auto size = input.size();
    std::unique_ptr<archive, decltype(&archive_read_free)> reader(archive_read_new(),
                                                                  archive_read_free);
    auto* tar = reader.get();
    if (!tar || archive_read_support_format_tar(tar) != ARCHIVE_OK ||
        archive_read_open_fd(tar, input.fd(), 65536) != ARCHIVE_OK) {
        throw std::runtime_error("Cannot open plain base archive: " + path.string());
    }
    Tree tree;
    off_t end = 0;
    archive_entry* header = nullptr;
    int rc;
    while ((rc = archive_read_next_header(tar, &header)) == ARCHIVE_OK) {
        const auto guest = guestPath(header);
        const auto [it, inserted] = tree.try_emplace(guest);
        if (!inserted) {
            throw std::runtime_error("Duplicate base archive path: " + guest.string());
        }
        auto& entry = it->second;
        entry.mode = archive_entry_mode(header);
        entry.uid = guestId(archive_entry_uid(header));
        entry.gid = guestId(archive_entry_gid(header));
        const auto length = archive_entry_size(header);
        const auto offset = archive_filter_bytes(tar, 0);
        if (archive_entry_hardlink(header) || archive_entry_sparse_count(header) != 0 ||
            offset < 0 || length < 0 || length > size - offset ||
            (!S_ISREG(entry.mode) && length != 0)) {
            throw std::runtime_error("Unsupported base archive entry: " + guest.string());
        }
        end = offset + length;
        if (S_ISREG(entry.mode)) {
            // Never materialize a guest pathname, symlink or device in the workspace.
            entry.source = work / std::to_string(tree.size());
            const RegularFile file(entry.source, O_WRONLY | O_CREAT | O_EXCL);
            if (archive_read_data_into_fd(tar, file.fd()) != ARCHIVE_OK || file.size() != length) {
                throw std::runtime_error("Cannot read base archive file: " + guest.string());
            }
        } else if (S_ISLNK(entry.mode)) {
            const char* link = archive_entry_symlink(header);
            if (!link || !*link || std::string_view(link).size() > 4096) {
                throw std::runtime_error("Invalid base archive symlink: " + guest.string());
            }
            entry.link = link;
        } else if (S_ISCHR(entry.mode) || S_ISBLK(entry.mode)) {
            const auto major = archive_entry_rdevmajor(header);
            const auto minor = archive_entry_rdevminor(header);
            if (major > 4095 || minor > 0xfffff) {
                throw std::runtime_error("Invalid base archive device: " + guest.string());
            }
            entry.major_number = static_cast<unsigned>(major);
            entry.minor_number = static_cast<unsigned>(minor);
        } else if (!S_ISDIR(entry.mode)) {
            throw std::runtime_error("Invalid base archive type: " + guest.string());
        }
    }
    if (rc != ARCHIVE_EOF || !tree.contains("/") || !S_ISDIR(tree.at("/").mode)) {
        throw std::runtime_error("Invalid base rootfs archive: " + path.string());
    }
    checkTrailer(input, end);
    // writeArchive always records every parent explicitly. Check after reading so
    // a later link cannot become an earlier file's parent, regardless of order.
    for (const auto& [guest, entry] : tree) {
        const auto parent = tree.find(guest.parent_path());
        if (parent == tree.end() || !S_ISDIR(parent->second.mode)) {
            throw std::runtime_error("Invalid base archive parent: " + guest.string());
        }
    }
    return tree;
}
} // namespace lightroot::rootfs
