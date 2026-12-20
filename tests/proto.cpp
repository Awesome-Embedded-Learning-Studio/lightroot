#include "base/fileio/file.hpp"
#include "base/network/download_cache.hpp"
#include "base/process/command.hpp"
#include "builder/distribution/apt.hpp"
#include "builder/profile.hpp"
#include "rootfs/validate.hpp"

#include <functional>
#include <iostream>
#include <map>
#include <stdexcept>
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

struct Scratch {
    fs::path path;
    Scratch() {
        char pattern[] = "/tmp/lightroot-test-XXXXXX";
        if (mkdtemp(pattern) == nullptr) {
            throw std::runtime_error("mkdtemp failed");
        }
        path = pattern;
    }
    ~Scratch() {
        std::error_code ec;
        fs::remove_all(path, ec);
    }
};

Profile edited_profile(std::string_view original, std::string_view replacement) {
    auto text = readFile("config/debian/trixie.toml");
    text.replace(text.find(original), original.size(), replacement);
    return Profile::parse(text);
}

// The sample Debian profile plus the mode section under test; parse() only
// reads the text, so no mode section at all is still a valid build profile.
std::string with_mode(std::string_view mode_section) {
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
    require(edited_profile("true", "false").no_man, "trim.man_pages");
    require(edited_profile("[\"curl\"]", R"(["curl", "vim"])").include.size() == 2,
            "additional packages");
    rejects("trixie", edited_profile, "trixie", "noble");
    rejects("boolean", edited_profile, "true", "1");
    rejects("amd64", edited_profile, "amd64", "arm64");
    rejects("Invalid package", edited_profile, "curl", "-oAPT::Get::AllowUnauthenticated=true");
    rejects("HTTPS", edited_profile, "https://", "http://");
    rejects("Unknown config key", edited_profile, "man_pages", "manual");
    rejects("Unknown config key", edited_profile, "[trim]", "[trim]\nunknown = true");
}

void package_probes() {
    constexpr std::string_view sample = "include = [\"curl\"]\nprobe = \"curl\"";
    const auto minimal = edited_profile(sample, "include = []");
    require(minimal.include.empty() && minimal.probe.empty(), "no implicit package or probe");
    require(edited_profile("probe = \"curl\"", "").probe.empty(), "include alone does not probe");
    const auto other = edited_profile(sample, "include = [\"wget\"]\nprobe = \"wget\"");
    require(other.probe == "wget" && other.include == Args{"wget"}, "alternate package probe");
    rejects("must be in packages.include", edited_profile, "probe = \"curl\"", "probe = \"wget\"");
    for (const auto* invalid : {"true", "\"\"", "\"../curl\"", "\"curl --version\"", "\"-o\""}) {
        rejects("Invalid package name in packages.probe", edited_profile, "probe = \"curl\"",
                std::string("probe = ") + invalid);
    }
}

void mode_paths(const fs::path& scratch) {
    const fs::path cwd = fs::current_path();
    const fs::path default_output = cwd / "out" / "debian-trixie-amd64";

    // No mode section means a build with the default output and a cache
    // beside it; the sample configs rely on exactly this behavior.
    const Profile defaults = Profile::parse(with_mode(""));
    require(defaults.archive.empty(), "no mode section builds");
    require(defaults.output == default_output, "default build output");
    require(defaults.cache == default_output.parent_path() / ".lightroot-cache",
            "default cache beside output");
    require(defaults.source == with_mode(""), "parse keeps the source text");

    // Relative paths resolve against the caller's working directory;
    // absolute paths pass through unchanged, trailing slashes are dropped.
    const Profile relative = Profile::parse(with_mode("[build]\noutput = \"out/img\"\n"));
    require(relative.output == cwd / "out" / "img", "relative output uses cwd");
    require(relative.cache == cwd / "out" / ".lightroot-cache", "cache default follows output");
    const Profile trailing = Profile::parse(with_mode("[build]\noutput = \"out/img/\"\n"));
    require(trailing.output == cwd / "out" / "img", "trailing slash dropped from output");
    require(trailing.cache == cwd / "out" / ".lightroot-cache", "cache skips the slash");
    const fs::path absolute = scratch / "abs-img";
    const Profile explicit_paths =
        Profile::parse(with_mode("[build]\noutput = \"" + absolute.string() + "\"\ncache = \"" +
                                 (scratch / "var-cache").string() + "\"\n"));
    require(explicit_paths.output == absolute, "absolute output kept");
    require(explicit_paths.cache == scratch / "var-cache", "absolute cache kept");

    // Verify mode: archive required, report tree under out/ by default.
    const Profile verify = Profile::parse(with_mode("[verify]\narchive = \"r.tar\"\n"));
    require(!verify.archive.empty() && verify.cache.empty(), "verify has no cache");
    require(verify.output == cwd / "out" / "debian-trixie-amd64-verify", "default verify output");
    const fs::path verify_out = cwd / "report";
    const Profile verify_explicit =
        Profile::parse(with_mode("[verify]\narchive = \"r.tar\"\noutput = \"report\"\n"));
    require(verify_explicit.output == verify_out, "explicit verify output");
    require(verify_explicit.archive == cwd / "r.tar", "verify archive resolved");

    // Malformed modes, path values and key names fail at parse time.
    rejects("mutually exclusive", &Profile::parse,
            with_mode("[build]\noutput = \"o\"\n[verify]\narchive = \"r.tar\"\n"));
    rejects("verify.archive", &Profile::parse, with_mode("[verify]\n"));
    rejects("differ", &Profile::parse, with_mode("[build]\noutput = \"o\"\ncache = \"o\"\n"));
    rejects("inside", &Profile::parse, with_mode("[build]\noutput = \"o\"\ncache = \"o/inner\"\n"));
    rejects("Expected a non-empty string", &Profile::parse, with_mode("[build]\noutput = 3\n"));
    rejects("Expected a non-empty string", &Profile::parse, with_mode("[build]\noutput = \"\"\n"));
    rejects("Unknown config key", &Profile::parse, with_mode("[build]\nunknown = \"x\"\n"));
    rejects("Unknown config key", &Profile::parse, with_mode("[verify]\nunknown = \"x\"\n"));
}

void inventory_and_cache(const fs::path& dir) {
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

void archive_links(const fs::path& dir) {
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
void archive_without_probe(const fs::path& dir) {
    const auto root = dir / "minimal";
    const auto tar = dir / "minimal.tar";
    const auto inventory = dir / "minimal.tsv";
    fs::create_directories(root / "bin");
    fs::create_directories(root / "etc");
    fs::create_directories(root / "var/lib/dpkg");
    fs::copy_file("/bin/sh", root / "bin/sh");
    writeFile(root / "etc/os-release", "ID=debian\nVERSION_CODENAME=trixie\n");
    const auto status = root / "var/lib/dpkg/status";
    writeFile(status,
              "Package: dash\nStatus: install ok installed\nVersion: 1\nArchitecture: amd64\n");
    const Command pack{Args{"tar", "--owner=0", "--group=0", "-C", root, "-cf", tar, "."}};
    pack.run();
    const RootfsValidator validator{"debian", "trixie", ""};
    const auto report = validator.validate(tar, inventory);
    require(report.at("all_pass").get<bool>() && report.at("checks").size() == 3,
            "basic validation without a package probe");
    require(readFile(inventory) == "package\tversion\tarchitecture\ndash\t1\tamd64\n",
            "inventory without a package probe");
    const RootfsValidator wrong_arch{"debian", "trixie", "", {"armhf", "arm"}};
    rejects("arm ELF", &RootfsValidator::validate, wrong_arch, tar, inventory);
    rejects("/usr/bin/wget", &RootfsValidator::validate,
            RootfsValidator{"debian", "trixie", "wget"}, tar, inventory);
    writeFile(status, "");
    pack.run();
    require(!validator.validate(tar, inventory).at("all_pass").get<bool>(), "empty inventory");
}
#endif

void process_output(const fs::path& dir) {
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
} // namespace

int main(int argc, char** argv) try {
    Scratch const scratch;
    if (argc == 3) {
        const fs::path sample = argv[1];
        auto const profile = Profile::parse(readFile(argv[2]));
        auto const tsv = scratch.path / "packages.tsv";
        const RootfsValidator validator{profile.name, profile.suite, profile.probe};
        auto report = validator.validate(sample / "rootfs.tar", tsv);
        require(report.at("checks").size() == 6 && report.at("all_pass").get<bool>(),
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
    package_probes();
    mode_paths(scratch.path);
    inventory_and_cache(scratch.path);
    archive_links(scratch.path);
#if defined(__x86_64__)
    archive_without_probe(scratch.path);
#endif
    process_output(scratch.path);
    return 0;
} catch (const std::exception& e) {
    std::cerr << e.what() << '\n';
    return 1;
}
