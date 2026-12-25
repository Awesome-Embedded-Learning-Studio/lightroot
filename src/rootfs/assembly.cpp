#include "rootfs/assembly.hpp"
#include "base/fileio/file.hpp"
#include "rootfs/export.hpp"

#include <array>
#include <cerrno>
#include <fstream>
#include <stdexcept>
#include <string>
#include <sys/stat.h>
#include <system_error>
#include <unistd.h>

namespace lightroot::rootfs {
namespace {
namespace fs = std::filesystem;

// The bits a tree entry keeps from its source: rwx plus the sticky bit,
// never setuid or setgid. Elevation needs an explicit rule.
constexpr mode_t PERMISSION_BITS = 0777 | S_ISVTX;

void checkPath(const fs::path& path) {
    if (!path.is_absolute() || path.native().size() > MAX_PATH_LENGTH ||
        path.native().contains('\0') || path.lexically_normal().native() != path.native() ||
        (path != "/" && !path.has_filename())) {
        throw std::invalid_argument("Expected an absolute, normalized guest path: " +
                                    path.string());
    }
}

Entry directory() {
    Entry entry;
    entry.mode = S_IFDIR | 0755;
    return entry;
}

void ensureDirectory(Tree& tree, const fs::path& path) {
    checkPath(path);
    fs::path parent;
    for (const auto& part : path) {
        parent /= part;
        const auto [it, inserted] = tree.try_emplace(parent, directory());
        if (!inserted && !S_ISDIR(it->second.mode)) {
            throw std::invalid_argument("Not a directory in rootfs: " + parent.string());
        }
    }
}

// Only leaf entries may replace other leaves. Never merge a directory through a link.
void put(Tree& tree, const fs::path& path, Entry entry, bool preserve_existing = false) {
    checkPath(path);
    ensureDirectory(tree, path.parent_path());
    const auto it = tree.find(path);
    if (it != tree.end() && S_ISDIR(it->second.mode) != S_ISDIR(entry.mode)) {
        throw std::invalid_argument("Directory collision in rootfs: " + path.string());
    }
    if (preserve_existing && it != tree.end() && !S_ISDIR(entry.mode)) {
        return;
    }
    tree.insert_or_assign(path, std::move(entry));
}

Entry symlinkEntry(const fs::path& target) {
    if (target.empty() || target.native().size() > MAX_PATH_LENGTH ||
        target.native().contains('\0')) {
        throw std::invalid_argument("Invalid symlink target: " + target.string());
    }
    Entry entry;
    entry.mode = S_IFLNK | 0777;
    entry.link = target;
    return entry;
}

Entry inputEntry(const fs::path& source) {
    const auto status = fs::symlink_status(source);
    if (fs::is_symlink(status)) {
        return symlinkEntry(fs::read_symlink(source));
    }
    if (!fs::is_directory(status) && !fs::is_regular_file(status)) {
        throw std::invalid_argument("Unsupported layer entry: " + source.string());
    }
    Entry entry;
    entry.source = source;
    // Never inherit a host setuid/setgid bit. Elevation requires an explicit rule.
    entry.mode = static_cast<mode_t>(fs::is_directory(status) ? S_IFDIR : S_IFREG) |
                 (static_cast<mode_t>(status.permissions()) & PERMISSION_BITS);
    return entry;
}

void addDevices(Tree& tree, const Device& device) {
    checkPath(device.path);
    if (device.count == 0 || device.count > 4096 || (!device.start && device.count != 1) ||
        device.start.value_or(0) > 1'000'000 || device.mode > 0777 || device.major_number > 4095 ||
        device.step == 0 ||
        device.minor_number + (static_cast<std::uint64_t>(device.count - 1) * device.step) >
            0xfffff) {
        throw std::invalid_argument("Invalid device range: " + device.path.string());
    }
    for (unsigned i = 0; i < device.count; ++i) {
        auto path = device.path;
        if (device.start) {
            path += std::to_string(*device.start + i);
        }
        if (tree.contains(path)) {
            throw std::invalid_argument("Duplicate device path: " + path.string());
        }
        Entry entry;
        entry.mode = static_cast<mode_t>(device.block ? S_IFBLK : S_IFCHR) | device.mode;
        entry.major_number = device.major_number;
        entry.minor_number = device.minor_number + (i * device.step);
        entry.uid = device.uid;
        entry.gid = device.gid;
        put(tree, path, std::move(entry));
    }
}

void applyPermissions(Tree& tree, const Permissions& rule) {
    checkPath(rule.path);
    auto it = tree.find(rule.path);
    if (it == tree.end() || (rule.recursive && !S_ISDIR(it->second.mode))) {
        throw std::invalid_argument("Invalid permissions path: " + rule.path.string());
    }
    if (rule.mode.value_or(0) > 07777 || (rule.recursive && rule.mode)) {
        throw std::invalid_argument("Mode must apply to a single path: " + rule.path.string());
    }
    const auto prefix = rule.path == "/" ? std::string("/") : rule.path.string() + "/";
    do {
        auto& entry = it->second;
        entry.uid = rule.uid.value_or(entry.uid);
        entry.gid = rule.gid.value_or(entry.gid);
        if (rule.mode) {
            if (S_ISLNK(entry.mode)) {
                throw std::invalid_argument("Cannot set mode on symlink: " + rule.path.string());
            }
            entry.mode = (entry.mode & S_IFMT) | *rule.mode;
        }
        ++it;
    } while (rule.recursive && it != tree.end() && it->first.native().starts_with(prefix));
}

// Copy bytes only. copy_file could temporarily grant setuid from the source mode.
void exportFile(const fs::path& source, const fs::path& destination) {
    std::ifstream input(source, std::ios::binary);
    std::ofstream output(destination, std::ios::binary | std::ios::noreplace);
    std::array<char, IO_BUFFER_SIZE> buffer;
    while (input && output) {
        input.read(buffer.data(), buffer.size());
        output.write(buffer.data(), input.gcount());
    }
    output.close();
    if (!input.eof() || input.bad() || !output) {
        throw std::runtime_error("Failed to export file: " + destination.string());
    }
}
} // namespace

Tree assemble(const Assembly& spec, const fs::path& work) {
    Tree tree;
    std::set<fs::path> base_directories;
    if (spec.base_archive.empty()) {
        tree.emplace("/", directory());
    } else {
        tree = importArchive(spec.base_archive, work);
        for (const auto& [path, entry] : tree) {
            if (S_ISDIR(entry.mode)) {
                base_directories.insert(path);
            }
        }
    }
    for (const auto& path : spec.directories) {
        ensureDirectory(tree, path);
    }
    for (const auto& layer : spec.layers) {
        if (!fs::is_directory(fs::symlink_status(layer))) {
            throw std::invalid_argument("Expected a layer directory: " + layer.string());
        }
        const bool preserve = spec.preserve_existing_layers.contains(layer);
        for (const auto& file : fs::recursive_directory_iterator(layer)) {
            const auto guest = fs::path("/") / file.path().lexically_relative(layer);
            auto entry = inputEntry(file.path());
            // An application's parent directories must not reset base ownership or mode.
            // An explicit permissions rule can still change them after all layers merge.
            if (S_ISDIR(entry.mode) && base_directories.contains(guest)) {
                continue;
            }
            put(tree, guest, std::move(entry), preserve);
        }
    }
    for (const auto& [path, source] : spec.files) {
        auto entry = inputEntry(source);
        if (!S_ISREG(entry.mode)) {
            throw std::invalid_argument("Expected a regular file: " + source.string());
        }
        put(tree, path, std::move(entry));
    }
    for (const auto& [path, target] : spec.links) {
        put(tree, path, symlinkEntry(target));
    }
    for (const auto& device : spec.devices) {
        addDevices(tree, device);
    }
    for (const auto& rule : spec.permissions) {
        applyPermissions(tree, rule);
    }
    return tree;
}

DirectoryExport exportDirectory(const Tree& tree, const fs::path& destination) {
    DirectoryExport result{.ownership_preserved = geteuid() == 0};
    if (!tree.contains("/") || !S_ISDIR(tree.at("/").mode)) {
        throw std::invalid_argument("Missing rootfs directory");
    }
    // Create only directories and files first, with no guest symlinks on disk.
    for (const auto& [guest, entry] : tree) {
        checkPath(guest);
        const auto path = destination / guest.relative_path();
        if (S_ISDIR(entry.mode)) {
            if (!fs::create_directory(path)) {
                throw std::runtime_error("Refusing to reuse export directory: " + path.string());
            }
        } else if (S_ISREG(entry.mode)) {
            exportFile(entry.source, path);
        } else if (S_ISCHR(entry.mode) || S_ISBLK(entry.mode)) {
            ++result.skipped_devices;
        } else if (!S_ISLNK(entry.mode)) {
            throw std::invalid_argument("Unsupported export entry: " + guest.string());
        }
    }
    // Finish children before creating parent links or making directories read-only.
    for (auto it = tree.rbegin(); it != tree.rend(); ++it) { // NOLINT(modernize-loop-convert)
        const auto& [guest, entry] = *it;
        if (S_ISCHR(entry.mode) || S_ISBLK(entry.mode)) {
            continue;
        }
        const auto path = destination / guest.relative_path();
        if (S_ISLNK(entry.mode)) {
            fs::create_symlink(entry.link, path);
        }
        if (result.ownership_preserved && lchown(path.c_str(), entry.uid, entry.gid) != 0) {
            throw std::system_error(errno, std::generic_category(), path.string());
        }
        if (!S_ISLNK(entry.mode)) {
            fs::permissions(path, static_cast<fs::perms>(entry.mode & PERMISSION_BITS));
            if ((entry.mode & (S_ISUID | S_ISGID)) != 0) {
                ++result.stripped_setid;
            }
        }
    }
    return result;
}
} // namespace lightroot::rootfs
