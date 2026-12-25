#include "base/fileio/descriptor.hpp"
#include "base/fileio/file.hpp"
#include "base/fileio/temporary_directory.hpp"
#include "base/linux/rename.hpp"
#include "base/network/download_cache.hpp"
#include "base/process/command.hpp"
#include "builder/distribution/apt.hpp"
#include "builder/profile.hpp"
#include "rootfs/validate.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cerrno>
#include <cstring>
#include <fcntl.h>
#include <filesystem>
#include <format>
#include <functional>
#include <iostream>
#include <map>
#include <stdexcept>
#include <sys/stat.h>
#include <unistd.h>
#include <utility>

namespace {
using namespace lightroot;
using nlohmann::json;
namespace fs = std::filesystem;

void require(bool pass, std::string_view message) {
    if (!pass) {
        throw std::runtime_error(std::string(message));
    }
}

template <class Fn, class... Arguments>
void rejects(std::string_view needle, Fn f, Arguments&&... args) {
    try {
        std::invoke(f, std::forward<Arguments>(args)...);
    } catch (const std::exception& e) {
        if (std::string_view(e.what()).contains(needle)) {
            return;
        }
        throw;
    }
    throw std::runtime_error("Expected error: " + std::string(needle));
}

Profile editedProfile(std::string_view original, std::string_view replacement) {
    auto text = readFile("config/debian/trixie.toml");
    text.replace(text.find(original), original.size(), replacement);
    return Profile::parse(text);
}

// The sample Debian profile plus the mode section under test; parse() only
// reads the text, so no mode section at all is still a valid build profile.
std::string withMode(std::string_view mode_section) {
    auto text = readFile("config/debian/trixie.toml");
    text += mode_section;
    return text;
}

void profiles() {
    auto const deb = Profile::parse(readFile("config/debian/trixie.toml"));
    auto const ubuntu = Profile::parse(readFile("config/ubuntu/noble.toml"));
    require(!deb.no_man && deb.key_package == "debian-archive-keyring", "Debian defaults");
    require(ubuntu.key_package == "ubuntu-keyring", "Ubuntu key");
    require(deb.architecture == "amd64" && ubuntu.architecture == "amd64", "APT architecture");
    require(deb.probe == "curl" && ubuntu.probe == "curl", "sample probes");
    require(editedProfile("true", "false").no_man, "trim.man_pages");
    require(editedProfile("[\"curl\"]", R"(["curl", "vim"])").include.size() == 2,
            "additional packages");
    rejects("trixie", editedProfile, "trixie", "noble");
    rejects("boolean", editedProfile, "true", "1");
    rejects("amd64", editedProfile, "amd64", "arm64");
    rejects("Invalid package", editedProfile, "curl", "-oAPT::Get::AllowUnauthenticated=true");
    rejects("HTTPS", editedProfile, "https://", "http://");
    rejects("Unknown config key", editedProfile, "man_pages", "manual");
    rejects("Unknown config key", editedProfile, "[trim]", "[trim]\nunknown = true");
}

void packageProbes() {
    constexpr std::string_view SAMPLE = "include = [\"curl\"]\nprobe = \"curl\"";
    const auto minimal = editedProfile(SAMPLE, "include = []");
    require(minimal.include.empty() && minimal.probe.empty(), "no implicit package or probe");
    require(editedProfile("probe = \"curl\"", "").probe.empty(), "include alone does not probe");
    const auto other = editedProfile(SAMPLE, "include = [\"wget\"]\nprobe = \"wget\"");
    require(other.probe == "wget" && other.include == Args{"wget"}, "alternate package probe");
    rejects("must be in packages.include", editedProfile, "probe = \"curl\"", "probe = \"wget\"");
    for (const auto* invalid : {"true", "\"\"", "\"../curl\"", "\"curl --version\"", "\"-o\""}) {
        rejects("Invalid package name in packages.probe", editedProfile, "probe = \"curl\"",
                std::string("probe = ") + invalid);
    }
}

void modePaths(const fs::path& scratch) {
    const fs::path cwd = fs::current_path();
    const fs::path default_output = cwd / "out" / "debian-trixie-amd64";

    // No mode section means a build with the default output and a cache
    // beside it; the sample configs rely on exactly this behavior.
    const Profile defaults = Profile::parse(withMode(""));
    require(defaults.archive.empty(), "no mode section builds");
    require(defaults.output == default_output, "default build output");
    require(defaults.cache == default_output.parent_path() / ".lightroot-cache",
            "default cache beside output");
    require(defaults.source == withMode(""), "parse keeps the source text");

    // Relative paths resolve against the caller's working directory;
    // absolute paths pass through unchanged, trailing slashes are dropped.
    const Profile relative = Profile::parse(withMode("[build]\noutput = \"out/img\"\n"));
    require(relative.output == cwd / "out" / "img", "relative output uses cwd");
    require(relative.cache == cwd / "out" / ".lightroot-cache", "cache default follows output");
    const Profile trailing = Profile::parse(withMode("[build]\noutput = \"out/img/\"\n"));
    require(trailing.output == cwd / "out" / "img", "trailing slash dropped from output");
    require(trailing.cache == cwd / "out" / ".lightroot-cache", "cache skips the slash");
    const fs::path absolute = scratch / "abs-img";
    const Profile explicit_paths =
        Profile::parse(withMode("[build]\noutput = \"" + absolute.string() + "\"\ncache = \"" +
                                (scratch / "var-cache").string() + "\"\n"));
    require(explicit_paths.output == absolute, "absolute output kept");
    require(explicit_paths.cache == scratch / "var-cache", "absolute cache kept");

    // Verify mode: archive required, report tree under out/ by default.
    const Profile verify = Profile::parse(withMode("[verify]\narchive = \"r.tar\"\n"));
    require(!verify.archive.empty() && verify.cache.empty(), "verify has no cache");
    require(verify.output == cwd / "out" / "debian-trixie-amd64-verify", "default verify output");
    const fs::path verify_out = cwd / "report";
    const Profile verify_explicit =
        Profile::parse(withMode("[verify]\narchive = \"r.tar\"\noutput = \"report\"\n"));
    require(verify_explicit.output == verify_out, "explicit verify output");
    require(verify_explicit.archive == cwd / "r.tar", "verify archive resolved");

    // Malformed modes, path values and key names fail at parse time.
    rejects("mutually exclusive", &Profile::parse,
            withMode("[build]\noutput = \"o\"\n[verify]\narchive = \"r.tar\"\n"));
    rejects("verify.archive", &Profile::parse, withMode("[verify]\n"));
    rejects("differ", &Profile::parse, withMode("[build]\noutput = \"o\"\ncache = \"o\"\n"));
    rejects("inside", &Profile::parse, withMode("[build]\noutput = \"o\"\ncache = \"o/inner\"\n"));
    rejects("Expected a non-empty string", &Profile::parse, withMode("[build]\noutput = 3\n"));
    rejects("Expected a non-empty string", &Profile::parse, withMode("[build]\noutput = \"\"\n"));
    rejects("Unknown config key", &Profile::parse, withMode("[build]\nunknown = \"x\"\n"));
    rejects("Unknown config key", &Profile::parse, withMode("[verify]\nunknown = \"x\"\n"));
}

void inventoryAndCache(const fs::path& dir) {
    const DownloadCache cache{dir};
    auto const inventory = dir / "packages.tsv";
    json plan = {{"packages", {{"pkg_1%3a2_amd64.deb", nullptr}}}};
    writeFile(inventory, "package\tversion\tarchitecture\npkg\t1:2\tamd64\n");
    apt::Backend::checkInventory(inventory, plan);
    writeFile(inventory, "package\tversion\tarchitecture\npkg\t2\tamd64\n");
    rejects("differ", apt::Backend::checkInventory, inventory, plan);
    const std::string digest = "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad";
    writeFile(dir / digest, "abc");
    const Download item{.url = "file:///not-a-network-download", .bytes = 3, .digest = digest};
    cache.fetch({item});
    require(cache.hit(item), "cache hit after fetch");
    cache.fetch({item});
    writeFile(dir / digest, "xyz");
    require(!cache.hit(item), "tampered cache entry no longer hits");
    rejects("file://", &DownloadCache::fetch, cache, std::vector<Download>{item});
    rejects("digest", &DownloadCache::fetch, cache,
            std::vector<Download>{{.url = "", .bytes = 0, .digest = "../outside"}});
}

void archiveLinks(const fs::path& dir) {
    const RootfsValidator validator{"debian", "trixie", ""};
    const auto root = dir / "tree";
    fs::create_directories(root / "etc");
    const auto link = root / "etc/os-release";
    const auto tar = dir / "test.tar";
    const std::map<std::string, std::string> invalid = {
        {"../../outside", "escapes root"},
        {"os-release", "too many links"},
        {"/usr/lib/os-release", "missing file"},
    };
    for (const auto& [target, error] : invalid) {
        fs::create_symlink(target, link);
        const Command pack{Args{"tar", "-C", root, "-cf", tar, "."}};
        pack.run();
        rejects(error, &RootfsValidator::validate, validator, tar, dir / "unused.tsv");
        fs::remove(link);
    }
}

#if defined(__x86_64__)
// Use the native shell as a target ELF fixture without executing anything from the tar.
void archiveWithoutProbe(const fs::path& dir) {
    const auto root = dir / "minimal";
    const auto tar = dir / "minimal.tar";
    const auto inventory = dir / "minimal.tsv";
    fs::create_directories(root / "bin");
    fs::create_directories(root / "etc");
    fs::create_directories(root / "var/lib/dpkg");
    fs::copy_file("/bin/sh", root / "bin/sh");
    writeFile(root / "etc/os-release", "ID=debian\nVERSION_CODENAME=trixie\n");
    const auto status = root / "var/lib/dpkg/status";
    writeFile(
        status,
        "Package: dash\nStatus: install ok installed\nVersion: 1\nArchitecture: amd64\n\n"
        "Package: kept\nStatus: hold ok installed\nVersion: 2\nArchitecture: amd64\n\n"
        "Package: gone\nStatus: deinstall ok config-files\nVersion: 3\nArchitecture: amd64\n");
    const Command pack{Args{"tar", "--owner=0", "--group=0", "-C", root, "-cf", tar, "."}};
    pack.run();
    const RootfsValidator validator{"debian", "trixie", ""};
    const auto report = validator.validate(tar, inventory);
    require(report.allPass() && report.checkIds() ==
                                    std::vector<std::string>{"os-release", "dpkg-status", "bin-sh"},
            "basic validation without a package probe");
    require(readFile(inventory) ==
                "package\tversion\tarchitecture\ndash\t1\tamd64\nkept\t2\tamd64\n",
            "held packages count as installed, removed ones do not");
    const RootfsValidator wrong_arch{"debian", "trixie", "", {"armhf", "arm"}};
    rejects("arm ELF", &RootfsValidator::validate, wrong_arch, tar, inventory);
    rejects("/usr/bin/wget", &RootfsValidator::validate,
            RootfsValidator{"debian", "trixie", "wget"}, tar, inventory);
    // A probe whose loader and library are absent fails two checks, not the run.
    fs::create_directories(root / "usr/bin");
    fs::copy_file("/bin/sh", root / "usr/bin/wget");
    const Command with_probe{Args{"tar", "--owner=0", "--group=0", "-C", root, "-cf", tar, "."}};
    with_probe.run();
    const auto broken = RootfsValidator{"debian", "trixie", "wget"}.validate(tar, inventory);
    bool interpreter_passed = true;
    bool libraries_passed = true;
    for (const auto& check : json::parse(broken.dumpChecks())) {
        if (check["id"] == "interpreter") {
            interpreter_passed = check["pass"].get<bool>();
        }
        if (check["id"] == "shared-libs") {
            libraries_passed = check["pass"].get<bool>();
        }
    }
    require(!broken.allPass() && !interpreter_passed && !libraries_passed,
            "a missing loader and a missing library fail their checks");
    // A soname that resolves to something that is not an ELF image throws.
    fs::create_directories(root / "lib/x86_64-linux-gnu");
    writeFile(root / "lib/x86_64-linux-gnu/libc.so.6", "not elf");
    with_probe.run();
    rejects("ELF", &RootfsValidator::validate, RootfsValidator{"debian", "trixie", "wget"}, tar,
            inventory);
    fs::remove_all(root / "lib");
    fs::remove_all(root / "usr/bin");
    writeFile(status, "");
    pack.run();
    require(!validator.validate(tar, inventory).allPass(), "empty inventory");
}
#endif

void importLongNames(const fs::path& dir) {
    // A member name past the ustar limit travels through a GNU long-name
    // entry and still lands in the tree and the metadata check.
    const auto root = dir / "names";
    const std::string component(120, 'n');
    fs::create_directories(root / component / component);
    writeFile(root / component / component / "leaf", "x");
    const auto tar = dir / "names.tar";
    const Command pack{Args{"tar", "-b", "1", "-cf", tar, "-C", root, "."}};
    pack.run();
    const auto work = dir / "work";
    fs::create_directories(work);
    const auto tree = rootfs::importArchive(tar, work);
    const auto leaf = "/" / fs::path(component) / component / "leaf";
    require(tree.contains(leaf) && S_ISREG(tree.at(leaf).mode), "a long member name imports");
    const auto report = validateAssembly(tar, tree, {}, {});
    require(report.allPass(), "imported metadata matches the long-name archive");
}

void processOutput(const fs::path& dir) {
    const Command expansion{Args{"printf", "%s", "$(false)"}};
    require(expansion.capture() == "$(false)", "no shell expansion");
    for (const auto size : {0, 8192, 16385}) {
        const std::string text(size, 'x');
        const Command sized{Args{"printf", "%s", text}};
        require(sized.capture() == text, "truncated process output");
    }
    const Command passing{Args{"true"}};
    const Command failing{Args{"false"}};
    passing.run();
    rejects("false exited", &Command::run, failing);
    const Command scoped_env{Args{"printenv", "LIGHTROOT_TEST_VAR"},
                             Env{{"LIGHTROOT_TEST_VAR", "42"}}};
    require(scoped_env.capture() == "42\n", "extra environment entry");
    const fs::path piped = dir / "piped.txt";
    const Command producer{Args{"printf", "hello"}};
    const Command consumer{Args{"tee", piped}};
    producer.pipeTo(consumer);
    require(readFile(piped) == "hello", "pipeline carries stdout");
    rejects("false exited", &Command::pipeTo, failing, passing);
    rejects("false exited", &Command::pipeTo, passing, failing);
}

void fileHandles(const fs::path& dir) {
    const auto file = dir / "descriptor.txt";
    writeFile(file, "abc");
    int released = -1;
    {
        auto fd = FileDescriptor::open(file, O_RDONLY);
        require(fd.get() >= 0, "open returns a descriptor");
        char byte = 0;
        require(pread(fd.get(), &byte, 1, 1) == 1 && byte == 'b', "descriptor reads the file");
        FileDescriptor moved = std::move(fd);
        require(fd.get() < 0 && moved.get() >= 0, "move empties the source handle");
        released = moved.release();
        require(moved.get() < 0, "release empties the handle");
    }
    require(fcntl(released, F_GETFD) >= 0, "release keeps the descriptor open");
    close(released);

    FileDescriptor adopted(open(file.c_str(), O_RDONLY));
    const int raw = adopted.get();
    require(raw >= 0, "an adopted descriptor is open");
    adopted = FileDescriptor();
    require(fcntl(raw, F_GETFD) < 0 && errno == EBADF, "assignment closes the held descriptor");
    rejects((dir / "missing").string(), &FileDescriptor::open, dir / "missing", O_RDONLY,
            static_cast<mode_t>(0600));
}

void temporaryDirectories(const fs::path& dir) {
    fs::path released;
    {
        TemporaryDirectory temp(dir, ".probe");
        require(fs::is_directory(temp.path()) && temp.path().parent_path() == dir &&
                    temp.path().filename().string().starts_with(".probe-"),
                "temporary directory sits under its parent with its prefix");
        writeFile(temp.path() / "file", "x");
        TemporaryDirectory moved = std::move(temp);
        require(temp.path().empty() && fs::is_directory(moved.path()),
                "move hands the directory over");
        released = moved.release();
    }
    require(fs::exists(released / "file"), "release keeps the directory");

    fs::path staged;
    {
        TemporaryDirectory stage(dir, ".stage");
        staged = stage.path();
        renameNoReplace(released, stage.path() / "moved");
        require(!fs::exists(released) && fs::exists(stage.path() / "moved" / "file"),
                "renameNoReplace moves a tree");
        writeFile(stage.path() / "other", "y");
        rejects((stage.path() / "other").string(),
                [&] { renameNoReplace(stage.path() / "moved", stage.path() / "other"); });
        renameExchange(stage.path() / "moved", stage.path() / "other");
        require(readFile(stage.path() / "moved") == "y" &&
                    readFile(stage.path() / "other" / "file") == "x",
                "renameExchange swaps two paths");
    }
    require(!fs::exists(staged), "destruction removes the directory tree");
    rejects((dir / "missing").string(),
            [&](const fs::path& parent) { TemporaryDirectory missing(parent, ".never"); },
            dir / "missing");
}
void deviceRanges() {
    // Every boundary of a device range is refused before any entry is made.
    const auto build = [](const rootfs::Device& device) {
        rootfs::Assembly spec;
        spec.devices.push_back(device);
        return rootfs::assemble(spec);
    };
    const auto single =
        build(rootfs::Device{.path = "/dev/null", .major_number = 1, .minor_number = 3});
    require(single.contains("/dev/null") && S_ISCHR(single.at("/dev/null").mode) &&
                single.at("/dev/null").minor_number == 3,
            "a single device lands in the tree as a character node");
    const auto family = build(rootfs::Device{
        .path = "/dev/tty", .major_number = 5, .minor_number = 0, .start = 0, .count = 4});
    require(family.contains("/dev/tty0") && family.contains("/dev/tty3") &&
                family.at("/dev/tty3").minor_number == 3,
            "a device family appends its index and advances the minor number");
    rejects("Invalid device range", build, rootfs::Device{.path = "/dev/a", .count = 0});
    rejects("Invalid device range", build, rootfs::Device{.path = "/dev/a", .count = 2});
    rejects("Invalid device range", build,
            rootfs::Device{.path = "/dev/a", .start = 0, .count = 4097});
    rejects("Invalid device range", build, rootfs::Device{.path = "/dev/a", .major_number = 4096});
    rejects("Invalid device range", build,
            rootfs::Device{.path = "/dev/a", .minor_number = 0xfffff, .start = 0, .count = 2});
    rejects("Invalid device range", build, rootfs::Device{.path = "/dev/a", .mode = 01000});
    rejects("Invalid device range", build, rootfs::Device{.path = "/dev/a", .start = 0, .step = 0});
    rootfs::Assembly twice;
    twice.devices = {rootfs::Device{.path = "/dev/a", .major_number = 1, .minor_number = 4},
                     rootfs::Device{.path = "/dev/a", .major_number = 1, .minor_number = 5}};
    rejects("Duplicate device path",
            [&] { [[maybe_unused]] const auto tree = rootfs::assemble(twice); });
}

// A minimal ustar header block with a correct checksum, for crafting archives
// that tar itself would never produce.
std::string tarHeader(const std::string& name, char type, std::uint64_t size) {
    std::string block(512, '\0');
    std::memcpy(block.data(), name.data(), std::min(name.size(), std::size_t{100}));
    std::format_to(block.begin() + 100, "{:06o}", 0644);
    std::format_to(block.begin() + 108, "{:06o}", 0);
    std::format_to(block.begin() + 116, "{:06o}", 0);
    std::format_to(block.begin() + 124, "{:011o}", size);
    std::format_to(block.begin() + 136, "{:011o}", 0);
    std::fill(block.begin() + 148, block.begin() + 156, ' ');
    block[156] = type;
    std::memcpy(block.data() + 257,
                "ustar\0"
                "00",
                8);
    unsigned sum = 0;
    for (const char c : block) {
        sum += static_cast<unsigned char>(c);
    }
    std::format_to(block.begin() + 148, "{:06o}", sum);
    block[154] = '\0';
    block[155] = ' ';
    return block;
}

void malformedArchives(const fs::path& dir) {
    // The validator refuses a broken archive before it checks any file in it.
    const auto root = dir / "members";
    fs::create_directories(root);
    writeFile(root / "file", "x");
    const auto tar = dir / "members.tar";
    const Command pack{Args{"tar", "-b", "1", "-cf", tar, "-C", root, "file"}};
    pack.run();
    const auto bytes = readFile(tar);
    const RootfsValidator validator{"debian", "trixie", ""};
    const auto inventory = dir / "unused.tsv";

    writeFile(dir / "truncated.tar", std::string_view(bytes).substr(0, 300));
    rejects("cannot open tar", &RootfsValidator::validate, validator, dir / "truncated.tar",
            inventory);

    // A header whose size field is not octal fails the header check itself.
    writeFile(root / "second", "y");
    const Command pack_two{Args{"tar", "-b", "1", "-cf", tar, "-C", root, "file", "second"}};
    pack_two.run();
    std::string corrupt = readFile(tar);
    std::fill(corrupt.begin() + 1024 + 124, corrupt.begin() + 1024 + 136, 'z');
    writeFile(dir / "corrupt.tar", corrupt);
    rejects("invalid tar header", &RootfsValidator::validate, validator, dir / "corrupt.tar",
            inventory);

    // The same header and data blocks twice, followed by the original trailer.
    writeFile(dir / "twice.tar", bytes.substr(0, 1024) + bytes);
    rejects("duplicate tar path", &RootfsValidator::validate, validator, dir / "twice.tar",
            inventory);

    // A GNU long-name entry whose name exceeds the guest path limit.
    const std::string long_name(4200, 'd');
    std::string crafted = tarHeader("././@LongLink", 'L', long_name.size());
    crafted += long_name;
    crafted.append(512 - long_name.size() % 512, '\0');
    crafted += bytes;
    writeFile(dir / "long.tar", crafted);
    rejects("oversized tar pathname", &RootfsValidator::validate, validator, dir / "long.tar",
            inventory);

    // A directory where a regular file is required counts as a missing file.
    fs::create_directories(root / "etc/os-release");
    const auto directory = dir / "directory.tar";
    const Command pack_directory{Args{"tar", "-b", "1", "-cf", directory, "-C", root, "etc"}};
    pack_directory.run();
    rejects("missing file in tar: /etc/os-release", &RootfsValidator::validate, validator,
            directory, inventory);
}
} // namespace

int main(int argc, char** argv) try {
    const TemporaryDirectory scratch("/tmp", ".lightroot-test");
    if (argc == 3) {
        const fs::path sample = argv[1];
        auto const profile = Profile::parse(readFile(argv[2]));
        auto const tsv = scratch.path() / "packages.tsv";
        const RootfsValidator validator{profile.name, profile.suite, profile.probe};
        auto report = validator.validate(sample / "rootfs.tar", tsv);
        require(report.checkIds() == std::vector<std::string>{"os-release", "dpkg-status", "bin-sh",
                                                              "program-elf", "interpreter",
                                                              "shared-libs"} &&
                    report.allPass(),
                "Static checks failed");
        const auto repeat = validator.validate(sample / "rootfs.tar", tsv);
        require(repeat == report, "repeated validation returns the same report");
        require(readFile(tsv) == readFile(sample / "packages.tsv"),
                "Package inventory differs from sample");
        auto record = json::parse(readFile(sample / "build.json"));
        apt::Backend::checkInventory(tsv, record.at("inputs"));
        return 0;
    }
    profiles();
    packageProbes();
    importLongNames(scratch.path());
    deviceRanges();
    malformedArchives(scratch.path());
    fileHandles(scratch.path());
    temporaryDirectories(scratch.path());
    modePaths(scratch.path());
    inventoryAndCache(scratch.path());
    archiveLinks(scratch.path());
#if defined(__x86_64__)
    archiveWithoutProbe(scratch.path());
#endif
    processOutput(scratch.path());
    return 0;
} catch (const std::exception& e) {
    std::cerr << e.what() << '\n';
    return 1;
}
