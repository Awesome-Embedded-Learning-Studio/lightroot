#include "rootfs/assembly.hpp"

#include <archive.h>
#include <archive_entry.h>
#include <array>
#include <cerrno>
#include <fcntl.h>
#include <memory>
#include <stdexcept>
#include <system_error>
#include <unistd.h>

namespace lightroot::rootfs {
namespace {
namespace fs = std::filesystem;

class File {
public:
    File(const fs::path& path, unsigned flags)
        : fd_(open(path.c_str(), static_cast<int>(flags | O_CLOEXEC | O_NOFOLLOW), 0600)) {
        if (fd_ < 0) {
            throw std::system_error(errno, std::generic_category(), path.string());
        }
    }
    File(const File&) = delete;
    File& operator=(const File&) = delete;
    ~File() { close(fd_); }
    [[nodiscard]] int fd() const { return fd_; }

private:
    int fd_;
};

class TarWriter {
public:
    explicit TarWriter(const fs::path& path) : file_(path, O_CREAT | O_EXCL | O_WRONLY) {
        if (!writer_ || !header_) {
            throw std::bad_alloc();
        }
        check(archive_write_set_format_pax_restricted(writer_.get()));
        // Preserve Linux path bytes independently of the process locale.
        check(archive_write_set_options(writer_.get(), "hdrcharset=BINARY"));
        check(archive_write_open_fd(writer_.get(), file_.fd()));
    }

    void add(const fs::path& path, const Entry& entry) {
        auto* header = archive_entry_clear(header_.get());
        archive_entry_set_pathname(header, ("." + path.string()).c_str());
        archive_entry_set_mode(header, entry.mode);
        archive_entry_set_uid(header, entry.uid);
        archive_entry_set_gid(header, entry.gid);
        archive_entry_set_mtime(header, 0, 0);
        if (S_ISREG(entry.mode)) {
            addFile(entry.source);
        } else {
            if (S_ISLNK(entry.mode)) {
                archive_entry_set_symlink(header, entry.link.c_str());
            } else if (S_ISCHR(entry.mode) || S_ISBLK(entry.mode)) {
                archive_entry_set_rdevmajor(header, entry.major_number);
                archive_entry_set_rdevminor(header, entry.minor_number);
            }
            check(archive_write_header(writer_.get(), header));
        }
        check(archive_write_finish_entry(writer_.get()));
    }

    void finish() {
        check(archive_write_close(writer_.get()));
        if (fsync(file_.fd()) != 0) {
            throw std::system_error(errno, std::generic_category(), "sync rootfs archive");
        }
    }

private:
    void check(int rc) const {
        if (rc != ARCHIVE_OK) {
            const char* error = archive_error_string(writer_.get());
            throw std::runtime_error(error != nullptr ? error : "Cannot write rootfs archive");
        }
    }

    void addFile(const fs::path& source) {
        const File input(source, O_RDONLY | O_NONBLOCK);
        struct stat info{};
        if (fstat(input.fd(), &info) != 0 || !S_ISREG(info.st_mode)) {
            throw std::runtime_error("Invalid input file: " + source.string());
        }
        archive_entry_set_size(header_.get(), info.st_size);
        check(archive_write_header(writer_.get(), header_.get()));
        off_t total = 0;
        for (;;) {
            const auto n = read(input.fd(), buffer_.data(), buffer_.size());
            if (n == 0) {
                break;
            }
            if (n < 0 && errno == EINTR) {
                continue;
            }
            if (n < 0 || archive_write_data(writer_.get(), buffer_.data(), n) != n) {
                throw std::runtime_error("Failed to archive " + source.string());
            }
            total += n;
        }
        if (total != info.st_size) {
            throw std::runtime_error("Input changed while archiving " + source.string());
        }
    }

    File file_;
    std::unique_ptr<archive, decltype(&archive_write_free)> writer_{archive_write_new(),
                                                                    archive_write_free};
    std::unique_ptr<archive_entry, decltype(&archive_entry_free)> header_{archive_entry_new(),
                                                                          archive_entry_free};
    std::array<char, 65536> buffer_{};
};
} // namespace

void writeArchive(const Tree& tree, const fs::path& destination) {
    TarWriter writer(destination);
    for (const auto& [path, entry] : tree) {
        writer.add(path, entry);
    }
    writer.finish();
}
} // namespace lightroot::rootfs
