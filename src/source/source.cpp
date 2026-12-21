#include "source/source.hpp"

#include "base/checksum/sha256.hpp"

#include <algorithm>
#include <archive.h>
#include <archive_entry.h>
#include <cerrno>
#include <cstdlib>
#include <memory>
#include <stdexcept>
#include <string>
#include <sys/stat.h>
#include <system_error>
#include <utility>

namespace lightroot {
namespace fs = std::filesystem;
namespace {
struct Scratch {
    fs::path path;

    ~Scratch() {
        if (!path.empty()) {
            std::error_code ec;
            fs::remove_all(path, ec);
        }
    }
};

void populate(const DownloadCache& cache, const Download& file, const fs::path& local) {
    if (cache.hit(file)) {
        return;
    }
    if (!local.empty() && fs::weakly_canonical(fs::absolute(local).parent_path()) ==
                              fs::weakly_canonical(fs::absolute(cache.path()))) {
        throw std::runtime_error("Source cache must be separate from the local archive directory");
    }
    const auto status = fs::symlink_status(local);
    if (local.empty() || !fs::exists(status)) {
        if (file.url.empty()) {
            throw std::runtime_error("Missing local source archive: " + local.string());
        }
        cache.fetch({file});
        return;
    }
    if (!fs::is_regular_file(status) || fs::file_size(local) != file.bytes) {
        throw std::runtime_error("Invalid source archive or size: " + local.string());
    }

    // Verify the private copy, not the external file, before atomic publication.
    fs::create_directories(cache.path());
    auto pattern = (cache.path() / ".source-XXXXXX").string();
    if (mkdtemp(pattern.data()) == nullptr) {
        throw std::system_error(errno, std::generic_category(), "Cannot stage source archive");
    }
    const Scratch stage{pattern};
    const auto copy = stage.path / "archive";
    fs::copy_file(local, copy);
    fs::permissions(copy, fs::perms::owner_read | fs::perms::owner_write);
    if (fs::file_size(copy) != file.bytes || sha256(copy) != file.digest) {
        throw std::runtime_error("Source checksum mismatch: " + local.string());
    }
    fs::rename(copy, cache.fileFor(file));
}

fs::path memberPath(const char* name, const fs::path& directory) {
    if (name == nullptr) {
        throw std::runtime_error("Missing source archive entry name");
    }
    fs::path path{name};
    if (path.is_absolute() || std::ranges::find(path, "..") != path.end()) {
        throw std::runtime_error("Unsafe source archive path: " + path.string());
    }
    path = path.lexically_normal();
    if (!path.has_filename()) {
        path = path.parent_path();
    }
    if (path.empty() || *path.begin() != directory) {
        throw std::runtime_error("Unexpected source archive path: " + path.string());
    }
    return path;
}

void checkSymlink(const fs::path& path, const char* link) {
    const fs::path target{link != nullptr ? link : ""};
    if (target.empty() || target.is_absolute()) {
        throw std::runtime_error("Unsafe source symlink: " + path.string());
    }
    // Allow ../../lib/... links to ascend only from the actual parent,
    // never after a component that could itself resolve through another symlink.
    auto parent = path.parent_path();
    for (const auto& part : target) {
        if (part == "..") {
            if (!parent.has_parent_path()) {
                throw std::runtime_error("Unsafe source symlink: " + path.string());
            }
            parent = parent.parent_path();
        } else if (part != ".") {
            parent.clear();
        }
    }
}

void check(archive* reader, int result) {
    if (result != ARCHIVE_OK) {
        const char* message = archive_error_string(reader);
        throw std::runtime_error(message != nullptr ? message : "Cannot extract source archive");
    }
}

void extract(const fs::path& file, const fs::path& root, const fs::path& directory) {
    const std::unique_ptr<archive, decltype(&archive_read_free)> reader(archive_read_new(),
                                                                        archive_read_free);
    auto* input = reader.get();
    if (input == nullptr) {
        throw std::bad_alloc();
    }
    check(input, archive_read_support_filter_bzip2(input));
    check(input, archive_read_support_filter_gzip(input));
    check(input, archive_read_support_filter_xz(input));
    check(input, archive_read_support_filter_zstd(input));
    check(input, archive_read_support_format_tar(input));
    check(input, archive_read_open_filename(input, file.c_str(), 65536));

    // Reject absolute input names before prefixing our own absolute root. This
    // keeps extraction independent of the process working directory.
    // Release tarballs order generated configure/Makefile inputs by mtime. Replacing
    // that with extraction order makes make invoke a particular upstream automake.
    constexpr int FLAGS = ARCHIVE_EXTRACT_SECURE_NODOTDOT | ARCHIVE_EXTRACT_SECURE_SYMLINKS |
                          ARCHIVE_EXTRACT_NO_OVERWRITE | ARCHIVE_EXTRACT_PERM |
                          ARCHIVE_EXTRACT_TIME;
    archive_entry* entry = nullptr;
    for (;;) {
        const int result = archive_read_next_header(input, &entry);
        if (result == ARCHIVE_EOF) {
            break;
        }
        check(input, result);
        const auto path = memberPath(archive_entry_pathname(entry), directory);
        const auto type = archive_entry_filetype(entry);
        if (path == directory && type != AE_IFDIR) {
            throw std::runtime_error("Expected source directory: " + directory.string());
        }
        if (const auto* link = archive_entry_hardlink(entry)) {
            const auto target = root / memberPath(link, directory);
            if (!fs::is_regular_file(fs::symlink_status(target))) {
                throw std::runtime_error("Invalid source hardlink: " + path.string());
            }
            archive_entry_copy_hardlink(entry, target.c_str());
        } else if (type == AE_IFLNK) {
            checkSymlink(path, archive_entry_symlink(entry));
        } else if (type != AE_IFREG && type != AE_IFDIR) {
            throw std::runtime_error("Unsupported source entry: " + path.string());
        }
        archive_entry_copy_pathname(entry, (root / path).c_str());
        // Retain execute bits for tools, but never special bits or writable shared files.
        const auto owner = type == AE_IFDIR ? 0700U : 0600U;
        archive_entry_set_perm(entry, owner | (archive_entry_perm(entry) & 0755U));
        check(input, archive_read_extract(input, entry, FLAGS));
    }
    check(input, archive_read_close(input));
    if (!fs::is_directory(fs::symlink_status(root / directory))) {
        throw std::runtime_error("Missing source directory: " + directory.string());
    }
}
} // namespace

SourceFetcher::SourceFetcher(fs::path cache) : cache_(std::move(cache)) {}

fs::path SourceFetcher::unpack(const Source& source, const fs::path& destination,
                               const fs::path& local) const {
    if (!source.local.empty()) {
        // Never configure or patch the user's checkout in place. Only plain files and
        // directories belong in a local package, just as recorded by the input manifest.
        if (!fs::is_directory(fs::symlink_status(source.local)) ||
            !fs::create_directory(destination)) {
            throw std::runtime_error("Invalid local source or destination: " +
                                     source.local.string());
        }
        const auto root = fs::canonical(destination) / "src";
        fs::create_directory(root);
        for (const auto& item : fs::recursive_directory_iterator(source.local)) {
            const auto path = root / item.path().lexically_relative(source.local);
            const auto status = item.symlink_status();
            if (fs::is_directory(status)) {
                fs::create_directory(path);
            } else if (fs::is_regular_file(status)) {
                fs::copy_file(item.path(), path);
            } else {
                throw std::runtime_error("Invalid local source entry: " + item.path().string());
            }
        }
        return root;
    }
    const bool single = !source.filename.empty();
    const auto& name = single ? source.filename : source.directory;
    if (single != source.directory.empty() || name.empty() || name != name.filename() ||
        name == "." || name == "..") {
        throw std::runtime_error("Invalid source name: " + name.string());
    }
    if (mkdir(destination.c_str(), 0700) != 0) {
        throw std::system_error(errno, std::generic_category(), destination.string());
    }
    Scratch scratch{destination};
    const auto root = fs::canonical(destination);
    populate(cache_, source.download, local);
    const auto cached = cache_.fileFor(source.download);
    if (single) {
        fs::copy_file(cached, root / name);
    } else {
        extract(cached, root, name);
    }
    scratch.path.clear();
    return single ? root : root / name;
}
} // namespace lightroot
