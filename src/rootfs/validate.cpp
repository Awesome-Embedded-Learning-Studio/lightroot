#include "rootfs/validate.hpp"
#include "base/fileio/file.hpp"

#include <archive.h>
#include <archive_entry.h>
#include <gelf.h>
#include <nlohmann/json.hpp>
#include <sys/stat.h>

#include <algorithm>
#include <array>
#include <cctype>
#include <cstdio>
#include <deque>
#include <fstream>
#include <map>
#include <memory>
#include <sstream>
#include <stdexcept>
#include <string_view>
#include <utility>
#include <vector>

namespace lightroot {
namespace {
using nlohmann::json;
using std::runtime_error;
using std::string;
using std::filesystem::path;

struct Member {
    path target;
    mode_t mode;
    la_int64_t uid, gid, offset, size;
    dev_t major_number, minor_number;
};

class Tar {
    std::unique_ptr<FILE, int (*)(FILE*)> file_;
    std::map<path, Member> index_;

public:
    explicit Tar(const path& name) : file_(std::fopen(name.c_str(), "rb"), std::fclose) {
        if (!file_) {
            throw runtime_error("cannot open " + name.string());
        }
        std::unique_ptr<archive, decltype(&archive_read_free)> const reader(archive_read_new(),
                                                                            archive_read_free);
        auto* a = reader.get();
        if ((a == nullptr) || archive_read_support_format_tar(a) != ARCHIVE_OK ||
            archive_read_open_FILE(a, file_.get()) != ARCHIVE_OK) {
            throw runtime_error("cannot open tar: " + name.string());
        }
        archive_entry* e = nullptr;
        int rc = 0;
        while ((rc = archive_read_next_header(a, &e)) == ARCHIVE_OK) {
            if (archive_entry_pathname(e) == nullptr) {
                throw runtime_error("missing tar pathname");
            }
            path raw = archive_entry_pathname(e);
            path key = "/";
            if (raw.native().size() > rootfs::MAX_PATH_LENGTH) {
                throw runtime_error("oversized tar pathname");
            }
            for (const auto& part : raw) {
                if (part == ".." || part == "/") {
                    throw runtime_error("unsafe tar path: " + raw.string());
                }
                if (part != "." && !part.empty()) {
                    key /= part;
                }
            }
            const char* hard = archive_entry_hardlink(e);
            const char* sym = archive_entry_symlink(e);
            path target = (hard != nullptr) ? path("/") / hard : path((sym != nullptr) ? sym : "");
            if (target.native().size() > rootfs::MAX_PATH_LENGTH) {
                throw runtime_error("oversized link: " + key.string());
            }
            // Only plain tar is enabled. After a header, the consumed byte count
            // is the payload offset, including any preceding PAX records.
            Member m{
                .target = target,
                .mode = archive_entry_mode(e),
                .uid = archive_entry_uid(e),
                .gid = archive_entry_gid(e),
                .offset = archive_filter_bytes(a, 0),
                .size = archive_entry_size(e),
                .major_number = archive_entry_rdevmajor(e),
                .minor_number = archive_entry_rdevminor(e),
            };
            if (archive_entry_sparse_count(e) != 0) {
                m.offset = -1;
            }
            if (!index_.emplace(key, m).second) {
                throw runtime_error("duplicate tar path: " + key.string());
            }
        }
        if (rc != ARCHIVE_EOF) {
            throw runtime_error("invalid tar header in " + name.string());
        }
    }

    // Expand one link at a time so '..' applies to the resolved parent.
    [[nodiscard]] path resolve(const path& name) const {
        std::deque<path> todo(name.begin(), name.end());
        path current = "/";
        int links = 0;
        while (!todo.empty()) {
            auto const part = todo.front();
            todo.pop_front();
            if (part == "/") {
                current = "/";
                continue;
            }
            if (part == "." || part.empty()) {
                continue;
            }
            if (part == "..") {
                if (current == "/") {
                    throw runtime_error("link escapes root: " + name.string());
                }
                current = current.parent_path();
                continue;
            }
            current /= part;
            auto const it = index_.lower_bound(current);
            if (it == index_.end()) {
                return {};
            }
            if (it->first != current) {
                // A directory omitted from the tar must still have a child.
                if (!it->first.native().starts_with(current.native() + "/")) {
                    return {};
                }
                continue;
            }
            const auto& entry = it->second;
            if (!entry.target.empty()) {
                if (++links > 40) {
                    throw runtime_error("too many links: " + name.string());
                }
                current = current.parent_path();
                todo.insert(todo.begin(), entry.target.begin(), entry.target.end());
            } else if (!todo.empty() && !S_ISDIR(entry.mode)) {
                return {};
            }
        }
        auto const it = index_.find(current);
        return it != index_.end() && S_ISREG(it->second.mode) ? current : path{};
    }

    [[nodiscard]] const Member& at(const path& key) const { return index_.at(key); }

    void verifyMetadata(const rootfs::Tree& tree) const {
        if (index_.size() != tree.size()) {
            throw runtime_error("Archive entry count differs from installation plan");
        }
        for (const auto& [key, expected] : tree) {
            const auto it = index_.find(key);
            if (it == index_.end()) {
                throw runtime_error("Missing archive entry: " + key.string());
            }
            const auto& m = it->second;
            if (m.mode != expected.mode || std::cmp_not_equal(m.uid, expected.uid) ||
                std::cmp_not_equal(m.gid, expected.gid) ||
                m.target.native() != expected.link.native() ||
                m.major_number != expected.major_number ||
                m.minor_number != expected.minor_number) {
                throw runtime_error("Archive metadata mismatch: " + key.string());
            }
        }
    }

    [[nodiscard]] string read(const path& key) const {
        const auto& m = at(key);
        if (m.offset < 0 || m.size < 0 || m.size > 64LL * 1024 * 1024) {
            throw runtime_error("unsupported tar member size or layout: " + key.string());
        }
        string bytes(m.size, '\0');
        if ((std::fseek(file_.get(), m.offset, SEEK_SET) != 0) ||
            std::fread(bytes.data(), 1, bytes.size(), file_.get()) != bytes.size()) {
            throw runtime_error("cannot read tar member: " + key.string());
        }
        return bytes;
    }
};

struct ElfTarget {
    string architecture;
    unsigned char elf_class;
    GElf_Half machine;
    std::vector<path> library_dirs;
};

ElfTarget elfTarget(const string& arch) {
    if (arch == "x86_64") {
        return {.architecture = arch,
                .elf_class = ELFCLASS64,
                .machine = EM_X86_64,
                .library_dirs = {"/lib/x86_64-linux-gnu", "/usr/lib/x86_64-linux-gnu", "/lib",
                                 "/usr/lib", "/lib64", "/usr/lib64"}};
    }
    if (arch == "aarch64") {
        return {.architecture = arch,
                .elf_class = ELFCLASS64,
                .machine = EM_AARCH64,
                .library_dirs = {"/lib/aarch64-linux-gnu", "/usr/lib/aarch64-linux-gnu", "/lib",
                                 "/usr/lib", "/lib64", "/usr/lib64"}};
    }
    if (arch == "arm") {
        return {.architecture = arch,
                .elf_class = ELFCLASS32,
                .machine = EM_ARM,
                .library_dirs = {"/lib/arm-linux-gnueabihf", "/usr/lib/arm-linux-gnueabihf",
                                 "/lib/arm-linux-gnueabi", "/usr/lib/arm-linux-gnueabi", "/lib",
                                 "/usr/lib"}};
    }
    if (arch.empty()) {
        throw runtime_error("ELF programs require an architecture");
    }
    throw runtime_error("Unsupported ELF architecture: " + arch);
}

// One ELF image: the raw file bytes together with the libelf handle that
// points into them. The handle borrows the buffer, so both travel together
// and the image can be neither copied nor moved; readers take it by const
// reference and their lifetime never outlives the image they read.
class ElfImage {
    std::string bytes_;
    std::unique_ptr<Elf, decltype(&elf_end)> elf_;
    GElf_Ehdr header_{};
    std::vector<GElf_Phdr> loads_;
    GElf_Phdr dynamic_{};
    std::string interp_;

public:
    ElfImage(std::string bytes, const ElfTarget& target)
        : bytes_(std::move(bytes)), elf_(nullptr, elf_end) {
        if (elf_version(EV_CURRENT) == EV_NONE) {
            throw runtime_error("cannot initialize libelf");
        }
        elf_.reset(elf_memory(bytes_.data(), bytes_.size()));
        size_t count = 0;
        if (!elf_ || (gelf_getehdr(elf_.get(), &header_) == nullptr) ||
            header_.e_ident[EI_CLASS] != target.elf_class ||
            header_.e_ident[EI_DATA] != ELFDATA2LSB || header_.e_machine != target.machine ||
            (header_.e_type != ET_DYN && header_.e_type != ET_EXEC) ||
            (elf_getphdrnum(elf_.get(), &count) != 0) || (count == 0U)) {
            throw runtime_error("expected little-endian " + target.architecture +
                                " ELF executable or shared object");
        }
        readProgramHeaders(count);
    }

    ElfImage(const ElfImage&) = delete;
    ElfImage& operator=(const ElfImage&) = delete;

    [[nodiscard]] GElf_Half machine() const noexcept { return header_.e_machine; }

    [[nodiscard]] ::Elf* handle() const { return elf_.get(); }
    [[nodiscard]] GElf_Half type() const { return header_.e_type; }
    [[nodiscard]] const std::vector<GElf_Phdr>& loads() const { return loads_; }
    [[nodiscard]] const GElf_Phdr& dynamic() const { return dynamic_; }
    [[nodiscard]] const std::string& interp() const { return interp_; }

    // ET_DYN also covers shared libraries with no entry point. Only programs
    // need an entry backed by an executable segment.
    [[nodiscard]] bool hasEntry() const {
        return header_.e_entry != 0 && std::ranges::any_of(loads_, [this](const auto& p) {
                   return (p.p_flags & PF_X) != 0 && header_.e_entry >= p.p_vaddr &&
                          header_.e_entry - p.p_vaddr < p.p_filesz;
               });
    }

    // A view into the file bytes; the constructor has already bounds-checked
    // every program header against the buffer, so callers pass header-derived
    // offsets only.
    [[nodiscard]] std::string_view view(GElf_Off offset, GElf_Xword size) const {
        return {bytes_.data() + offset, static_cast<std::size_t>(size)};
    }

private:
    void readProgramHeaders(size_t count) {
        for (size_t i = 0; i < count; ++i) {
            GElf_Phdr p;
            if ((gelf_getphdr(elf_.get(), static_cast<int>(i), &p) == nullptr) ||
                p.p_offset > bytes_.size() ||
                p.p_filesz > static_cast<GElf_Xword>(bytes_.size()) - p.p_offset) {
                throw runtime_error("invalid ELF segment");
            }
            if (p.p_type == PT_LOAD) {
                loads_.push_back(p);
            }
            if (p.p_type == PT_DYNAMIC) {
                if (dynamic_.p_type == PT_DYNAMIC) {
                    throw runtime_error("multiple PT_DYNAMIC segments");
                }
                dynamic_ = p;
            }
            if (p.p_type == PT_INTERP) {
                readInterp(p);
            }
        }
        if (loads_.empty()) {
            throw runtime_error("no PT_LOAD segment");
        }
    }

    void readInterp(const GElf_Phdr& p) {
        if (!interp_.empty() || p.p_filesz < 2 || p.p_filesz > 4096 ||
            bytes_.find('\0', p.p_offset) != p.p_offset + p.p_filesz - 1) {
            throw runtime_error("invalid PT_INTERP");
        }
        interp_ = bytes_.substr(p.p_offset, p.p_filesz - 1);
    }
};

// The PT_DYNAMIC table of one ElfImage: a reading context over the image's
// dynamic segment and its string table. Holds the image by reference, so it
// is not copyable or movable either.
class DynamicTable {
    const ElfImage& image_;
    GElf_Addr strtab_ = 0;
    GElf_Addr strsz_ = 0;
    std::vector<GElf_Xword> names_;

public:
    explicit DynamicTable(const ElfImage& image) : image_(image) {
        // Read the dynamic segment directly, even for ELF files without
        // section headers.
        const GElf_Phdr& dynamic = image_.dynamic();
        const auto entry_size = gelf_fsize(image_.handle(), ELF_T_DYN, 1, EV_CURRENT);
        if (entry_size == 0U || dynamic.p_filesz == 0U || dynamic.p_filesz % entry_size != 0U) {
            throw runtime_error("invalid PT_DYNAMIC size");
        }
        auto* data = elf_getdata_rawchunk(image_.handle(), static_cast<int64_t>(dynamic.p_offset),
                                          static_cast<int64_t>(dynamic.p_filesz), ELF_T_DYN);
        for (int i = 0;; ++i) {
            GElf_Dyn d;
            if ((data == nullptr) || (gelf_getdyn(data, i, &d) == nullptr)) {
                throw runtime_error("invalid PT_DYNAMIC");
            }
            if (d.d_tag == DT_NULL) {
                break;
            }
            if (d.d_tag == DT_STRTAB) {
                strtab_ = d.d_un.d_ptr;
            }
            if (d.d_tag == DT_STRSZ) {
                strsz_ = d.d_un.d_val;
            }
            if (d.d_tag == DT_NEEDED) {
                names_.push_back(d.d_un.d_val);
            }
            if (names_.size() > 256) {
                throw runtime_error("too many DT_NEEDED entries");
            }
        }
    }

    DynamicTable(const DynamicTable&) = delete;
    DynamicTable& operator=(const DynamicTable&) = delete;

    // The string table of the first PT_LOAD segment that covers it; the
    // coverage check mirrors the constructor's segment bounds rules.
    [[nodiscard]] std::string_view stringTable(const GElf_Phdr& p) const {
        auto const offset = strtab_ - p.p_vaddr;
        return image_.view(p.p_offset + offset, strsz_);
    }

    // The DT_NEEDED sonames: locate the string table once, then read every
    // entry out of it. A static image may have relocations but no string table.
    [[nodiscard]] std::vector<string> sonames() const {
        if (names_.empty()) {
            return {};
        }
        const GElf_Phdr* segment = nullptr;
        for (const auto& p : image_.loads()) {
            auto const offset = strtab_ - p.p_vaddr;
            if (strtab_ >= p.p_vaddr && offset < p.p_filesz && strsz_ <= p.p_filesz - offset) {
                segment = &p;
                break;
            }
        }
        if (segment == nullptr) {
            throw runtime_error("invalid DT_STRTAB");
        }
        auto const table = stringTable(*segment);
        std::vector<string> result;
        result.reserve(names_.size());
        for (const auto pos : names_) {
            auto const end = table.find('\0', pos);
            if (end == std::string_view::npos || end == pos || end - pos > 255 ||
                table.substr(pos, end - pos).contains('/')) {
                throw runtime_error("invalid DT_NEEDED soname");
            }
            result.emplace_back(table.substr(pos, end - pos));
        }
        return result;
    }
};

struct Program {
    GElf_Half type;
    bool has_entry;
    string interp;
    std::vector<string> needed;
    GElf_Half machine;
};

Program readProgram(const ElfImage& image, bool dependencies) {
    Program result{.type = image.type(),
                   .has_entry = image.hasEntry(),
                   .interp = image.interp(),
                   .needed = {},
                   .machine = image.machine()};
    if (dependencies && image.dynamic().p_type == PT_DYNAMIC) {
        result.needed = DynamicTable(image).sonames();
    }
    return result;
}
using Fields = std::map<string, string>;
Fields fields(std::istream& in, char sep) {
    Fields result;
    for (string line; std::getline(in, line);) {
        if (sep == ':' && line.find_first_not_of(" \t\r") == string::npos) {
            break;
        }
        auto const split = line.find(sep);
        if (split == string::npos || line.find_first_of(" \t#") == 0) {
            continue;
        }
        auto key = line.substr(0, split);
        if (sep == ':') {
            for (char& c : key) {
                c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
            }
        }
        auto const start = line.find_first_not_of(" \t\r\"'", split + 1);
        if (start != string::npos) {
            result[key] = line.substr(start, line.find_last_not_of(" \t\r\"'") - start + 1);
        }
    }
    return result;
}

bool packages(const string& status, const path& inventory, const string& probe,
              const string& architecture, json& check) {
    std::istringstream in(status);
    std::vector<std::array<string, 3>> rows;
    while (in) {
        auto f = fields(in, ':');
        // dpkg keeps held packages installed; only the wanted action differs.
        if (f["status"] != "install ok installed" && f["status"] != "hold ok installed") {
            continue;
        }
        rows.push_back({f["package"], f["version"], f["architecture"]});
    }
    std::ranges::sort(rows);
    std::string text = "package\tversion\tarchitecture\n";
    auto& bad = check["unexpected_architectures"] = json::array();
    for (const auto& [pkg, version, arch] : rows) {
        if (pkg.empty() || version.empty() || arch.empty()) {
            throw runtime_error("incomplete dpkg record");
        }
        text += pkg + '\t' + version + '\t' + arch + '\n';
        if (pkg == probe) {
            check["package"] = {{"package", pkg}, {"version", version}, {"architecture", arch}};
        }
        if (arch != architecture && arch != "all") {
            bad.push_back({pkg, version, arch});
        }
    }
    writeFile(inventory, text);
    check["installed_count"] = rows.size();
    return !rows.empty() && (probe.empty() || check.contains("package")) && bad.empty();
}

class RootfsChecks {
    Tar tar_;
    ElfTarget target_;
    json checks_ = json::array();
    bool ok_ = true;

    void record(const string& id, bool pass, json details) {
        ok_ &= pass;
        details["id"] = id;
        details["pass"] = pass;
        checks_.push_back(std::move(details));
    }

    [[nodiscard]] path required(const path& name) const {
        auto key = tar_.resolve(name);
        if (key.empty()) {
            throw runtime_error("missing file in tar: " + name.string());
        }
        return key;
    }

    [[nodiscard]] Program inspectFile(const path& key, bool dependencies = false) const {
        try {
            const ElfImage image(tar_.read(key), target_);
            return readProgram(image, dependencies);
        } catch (const runtime_error& e) {
            throw runtime_error(key.string() + ": " + e.what());
        }
    }

    Program program(const string& id, const path& name, bool dependencies) {
        auto key = required(name);
        auto elf = inspectFile(key, dependencies);
        const auto& m = tar_.at(key);
        bool executable = (m.mode & 0111U) != 0U;
        json details = {
            {"requested", name},
            {"final", key},
            {"uid", m.uid},
            {"gid", m.gid},
            {"executable", executable},
            {"e_machine", target_.machine},
            {"e_machine_code", elf.machine},
            {"interp", elf.interp},
        };
        if (dependencies) {
            details["needed"] = elf.needed;
        }
        record(id, executable && (m.uid == 0) && (m.gid == 0), details);
        return elf;
    }

    void dependencies(const Program& binary, bool require_libs) {
        auto loader = tar_.resolve(binary.interp);
        record("interpreter",
               binary.interp.starts_with('/') && !loader.empty() &&
                   ((tar_.at(loader).mode & 0111U) != 0U) && inspectFile(loader).has_entry,
               {{"expected", binary.interp}, {"final", loader}});
        json libs = json::array();
        bool found = !require_libs || !binary.needed.empty();
        for (const auto& so : binary.needed) {
            path key;
            for (const auto& dir : target_.library_dirs) {
                key = tar_.resolve(dir / so);
                if (!key.empty()) {
                    break;
                }
            }
            if (key.empty()) {
                found = false;
            } else if (inspectFile(key).type != ET_DYN) {
                throw runtime_error("Expected an ELF shared object: " + key.string());
            }
            libs.push_back({{"soname", so}, {"final", key}});
        }
        record("shared-libs", found, {{"libs", libs}});
    }

    void assemblyProgram(const path& name, bool require_static) {
        const auto key = required(name);
        if ((tar_.at(key).mode & 0111U) == 0) {
            throw runtime_error("Not executable: " + name.string());
        }
        const auto elf = inspectFile(key, true);
        if (!elf.has_entry) {
            throw runtime_error("Missing executable ELF entry point: " + name.string());
        }
        const bool is_static = elf.interp.empty() && elf.needed.empty();
        if (require_static && (elf.type != ET_EXEC || !is_static)) {
            throw runtime_error("Expected static ET_EXEC without PT_INTERP or DT_NEEDED: " +
                                name.string());
        }
        record(target_.architecture, true,
               {{"requested", name},
                {"final", key},
                {"e_machine", target_.machine},
                {"e_machine_code", elf.machine},
                {"e_type", elf.type},
                {"interp", elf.interp},
                {"needed", elf.needed},
                {"static", is_static}});
        if (!is_static) {
            dependencies(elf, false);
        }
    }

public:
    RootfsChecks(const path& archive, ElfTarget target)
        : tar_(archive), target_(std::move(target)) {}

    json assembly(const rootfs::Tree& tree, const std::vector<path>& files,
                  const rootfs::ElfChecks& elf) && {
        tar_.verifyMetadata(tree);
        record("metadata", true, {{"entries", tree.size()}});
        for (const auto& name : files) {
            record("required", true, {{"requested", name}, {"final", required(name)}});
        }
        for (const auto& name : elf.programs) {
            assemblyProgram(name, false);
        }
        for (const auto& name : elf.static_programs) {
            assemblyProgram(name, true);
        }
        return {{"all_pass", ok_}, {"checks", std::move(checks_)}};
    }

    json run(const string& distro, const string& suite, const path& inventory, const string& probe,
             const string& architecture) && {
        std::istringstream os(tar_.read(required("/etc/os-release")));
        auto info = fields(os, '=');
        bool const matches = info["ID"] == distro && info["VERSION_CODENAME"] == suite;
        record("os-release", matches,
               {{"actual", info}, {"expected", {{"ID", distro}, {"VERSION_CODENAME", suite}}}});
        json status;
        bool const installed = packages(tar_.read(required("/var/lib/dpkg/status")), inventory,
                                        probe, architecture, status);
        record("dpkg-status", installed, std::move(status));
        program("bin-sh", "/bin/sh", false);
        if (!probe.empty()) {
            dependencies(program("program-elf", path("/usr/bin") / probe, true), true);
        }
        return {{"all_pass", ok_}, {"checks", std::move(checks_)}};
    }
};
} // namespace

ValidationReport validateAssembly(const path& archive, const rootfs::Tree& tree,
                                  const std::vector<path>& required, const rootfs::ElfChecks& elf) {
    ElfTarget target{};
    if (!elf.architecture.empty() || !elf.programs.empty() || !elf.static_programs.empty()) {
        target = elfTarget(elf.architecture);
        if (!elf.library_dirs.empty()) {
            target.library_dirs = elf.library_dirs;
        }
    }
    const auto report = RootfsChecks(archive, std::move(target)).assembly(tree, required, elf);
    return ValidationReport(report.dump());
}

RootfsValidator::RootfsValidator(std::string distro, std::string suite, std::string probe,
                                 rootfs::DebianTarget target)
    : distro_(std::move(distro)), suite_(std::move(suite)), probe_(std::move(probe)),
      target_(std::move(target)) {}

ValidationReport RootfsValidator::validate(const path& archive, const path& inventory) const {
    // A fresh RootfsChecks per call: the tar index and the check list never
    // leak between runs, and the validator itself stays reusable.
    auto report = RootfsChecks(archive, elfTarget(target_.machine))
                      .run(distro_, suite_, inventory, probe_, target_.architecture);
    report["archive"] = archive;
    return ValidationReport(report.dump());
}
} // namespace lightroot
