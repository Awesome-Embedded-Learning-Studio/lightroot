#include "builder/distribution/apt.hpp"
#include "base/checksum/sha256.hpp"
#include "base/fileio/file.hpp"
#include "base/process/command.hpp"

#include <algorithm>
#include <charconv>
#include <cstdint>
#include <iomanip>
#include <sstream>
#include <stdexcept>
#include <utility>

namespace lightroot::apt {
namespace {

bool validDigest(const std::string& value) {
    return value.size() == 64 && value.find_first_not_of("0123456789abcdef") == std::string::npos;
}

bool validArchive(const std::string& name) {
    return name.ends_with(".deb") &&
           name.find_first_not_of(
               "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789.+-~%_:") ==
               std::string::npos;
}

void checkWork(const fs::path& work) {
    if (!work.is_absolute() || fs::equivalent(work, "/") ||
        work.string().find_first_of("\"\\\r\n") != std::string::npos) {
        throw std::runtime_error("Invalid apt work directory: " + work.string());
    }
}

Args essentialNames(const json& plan) {
    auto names = plan.at("essential").get<Args>();
    if (names.empty()) {
        throw std::runtime_error("Empty essential package list");
    }
    for (const auto& name : names) {
        if (!validArchive(name) || !plan.at("packages").contains(name)) {
            throw std::runtime_error("Invalid essential package: " + name);
        }
    }
    return names;
}

// APT escapes version epochs (e.g. 1%3a) in its local archive names.
std::string inventoryRow(std::string_view name) {
    if (!name.ends_with(".deb")) {
        throw std::runtime_error("Invalid apt archive name");
    }
    name.remove_suffix(4);
    std::string row;
    for (std::size_t i = 0; i < name.size(); ++i) {
        if (name[i] != '%') {
            row += name[i] == '_' ? '\t' : name[i];
            continue;
        }
        unsigned char byte{};
        const std::string escape(name.substr(i + 1, 2));
        const auto* const end = escape.data() + escape.size();
        auto [ptr, ec] = std::from_chars(escape.data(), end, byte, 16);
        if (escape.size() != 2 || ptr != end || ec != std::errc{}) {
            throw std::runtime_error("Invalid apt filename escape: " + std::string(name));
        }
        row += static_cast<char>(byte);
        i += 2;
    }
    return row;
}

void checkRoot(const fs::path& root) {
    if (!root.is_absolute() || !fs::is_directory(root) || !fs::is_empty(root)) {
        throw std::runtime_error("Expected an empty root filesystem: " + root.string());
    }
}

// Copies every planned archive into the root's apt cache and verifies each
// one against the plan's size and digest before anything unpacks.
void stageArchives(const fs::path& root, const fs::path& cache, const json& plan) {
    const auto archives = root / "var/cache/apt/archives";
    fs::create_directories(archives / "partial");
    for (const auto& [name, package] : plan.at("packages").items()) {
        const auto digest = package.at(2).get<std::string>();
        if (!validArchive(name) || !validDigest(digest)) {
            throw std::runtime_error("Invalid apt package entry: " + name);
        }
        const auto target = archives / name;
        fs::copy_file(cache / digest, target);
        if (fs::file_size(target) != package.at(1).get<std::uint64_t>() ||
            sha256(target) != digest) {
            throw std::runtime_error("Package verification failed: " + name);
        }
    }
}

} // namespace

Backend::Backend(Profile profile, fs::path work)
    : profile_(std::move(profile)), work_(std::move(work)) {}

// Lays out the private APT tree: its own config, sources and dpkg state, so
// every apt call in this work directory sees only this profile's world.
void Backend::prepareTree(const std::string& source_line) const {
    const auto& work = work_;
    for (const auto* dir : {
             "etc/apt/apt.conf.d",
             "etc/apt/sources.list.d",
             "etc/apt/preferences.d",
             "var/lib/dpkg",
             "var/lib/apt/lists/partial",
             "var/cache/apt/archives/partial",
             "var/log/apt",
         }) {
        fs::create_directories(work / dir);
    }
    // APT_CONFIG is read before apt.conf.d, so even the hooks come from the private tree.
    const auto status = work / "var/lib/dpkg/status";
    writeFile(status, "");
    writeFile(work / "etc/apt/sources.list", source_line + "\n");
    writeFile(work / "apt.conf", "Dir \"" + work.string() +
                                     "\";\n"
                                     "Dir::State::status \"" +
                                     status.string() +
                                     "\";\n"
                                     "APT::Architecture \"" +
                                     profile_.architecture +
                                     "\";\n"
                                     "APT::Architectures { \"" +
                                     profile_.architecture +
                                     "\"; };\n"
                                     "pkgCacheGen::ForceEssential \",\";\n"
                                     "Acquire::Languages \"none\";\n"
                                     "Acquire::Retries \"3\";\n"
                                     "APT::Install-Recommends \"false\";\n");
}

// Refreshes the indexes with signature checking on and returns the one
// InRelease file the single mirror produced.
fs::path Backend::updateIndex() const {
    // APT_CONFIG keeps this update inside the private tree; without it
    // apt-get would refresh the host's own indexes.
    Command{{"apt-get", "--error-on=any", "update"}, aptEnv()}.run();
    fs::path index;
    for (const auto& file : fs::directory_iterator(work_ / "var/lib/apt/lists")) {
        if (!file.path().filename().string().ends_with("_InRelease")) {
            continue;
        }
        if (!index.empty()) {
            throw std::runtime_error("Multiple apt InRelease files");
        }
        index = file.path();
    }
    if (index.empty()) {
        throw std::runtime_error("Missing apt InRelease file");
    }
    return index;
}

std::string Backend::source() const {
    return "deb [signed-by=" + profile_.keyring + "] " + profile_.mirror + " " + profile_.suite +
           " main";
}

Env Backend::aptEnv() const {
    return {{"APT_CONFIG", (work_ / "apt.conf").string()}, {"LC_ALL", "C"}};
}

void Backend::addTargets(Args& cmd) const {
    cmd.insert(cmd.end(), {"?priority(required)", "apt", profile_.key_package});
    cmd.insert(cmd.end(), profile_.include.begin(), profile_.include.end());
}

json Backend::solve(Args* initial_order) const {
    Args cmd{
        "apt-get",         "-qq",     "--print-uris", "-o", "Acquire::ForceHash=SHA256",
        "--download-only", "install", "?essential",
    };
    if (initial_order == nullptr) {
        addTargets(cmd);
    }

    json packages = json::object();
    std::istringstream output(Command{cmd, aptEnv()}.capture());
    for (std::string line; std::getline(output, line);) {
        std::istringstream fields(line);
        std::string url;
        std::string name;
        std::string bytes;
        std::string hash;
        std::string extra;
        if (!(fields >> std::quoted(url, '\'') >> name >> bytes >> hash) || fields >> extra) {
            throw std::runtime_error("Malformed apt download: " + line);
        }
        std::uint64_t size{};
        const auto* const end = bytes.data() + bytes.size();
        auto [ptr, ec] = std::from_chars(bytes.data(), end, size);
        if (ec != std::errc{} || ptr != end || size == 0U ||
            !url.starts_with(profile_.mirror + "/") || !validArchive(name) ||
            packages.contains(name) || !hash.starts_with("SHA256:") ||
            !validDigest(hash.substr(7))) {
            throw std::runtime_error("Unexpected apt download: " + line);
        }
        packages[name] = json::array({url, size, hash.substr(7)});
        // The dpkg bootstrap needs APT's order, not JSON object key order.
        if (initial_order != nullptr) {
            initial_order->push_back(name);
        }
    }
    if (packages.empty()) {
        throw std::runtime_error("Empty apt solution");
    }
    return packages;
}

json Backend::plan() {
    checkWork(work_);
    const auto source_line = source();
    prepareTree(source_line);
    const auto index = updateIndex();

    Args essential;
    const auto initial = solve(&essential);
    const auto packages = solve(nullptr);
    for (const auto& [name, package] : initial.items()) {
        if (!packages.contains(name) || packages.at(name) != package) {
            throw std::runtime_error("Essential and minbase plans disagree on " + name);
        }
    }
    return {
        {"source", source_line},
        {"inrelease_sha256", sha256(index)},
        {"signature_check", "apt-get update --error-on=any with signed-by succeeded"},
        {"keyring_sha256", sha256(profile_.keyring)},
        {"essential", essential},
        {"packages", packages},
    };
}

// Unpacks the dpkg bootstrap by streaming each essential archive's tarball
// straight into one tar process, so /bin/sh and dpkg exist before any
// maintainer script runs.
void Backend::unpackEssential(const fs::path& root, const fs::path& archives,
                              const json& plan) const {
    Args tar{"tar", "-C", root.string(), "--keep-directory-symlink"};
    if (profile_.no_man) {
        tar.emplace_back("--exclude=./usr/share/man/*");
    }
    tar.insert(tar.end(), {"-xf", "-"});
    for (const auto& name : essentialNames(plan)) {
        Command{{"dpkg-deb", "--fsys-tarfile", (archives / name).string()}}.pipeTo(Command{tar});
    }
    if (profile_.no_man) {
        const auto rules = root / "etc/dpkg/dpkg.cfg.d";
        fs::create_directories(rules);
        writeFile(rules / "01_lightroot", "path-exclude=/usr/share/man/*\n");
    }
}

void Backend::extract(const fs::path& root, const fs::path& cache, const json& plan) const {
    checkRoot(root);
    stageArchives(root, cache, plan);
    unpackEssential(root, root / "var/cache/apt/archives", plan);
}

// Seeds the target with dpkg's minimal state and the policy stub that keeps
// maintainer scripts from starting services.
void Backend::prepareTarget(const fs::path& root, const fs::path& dpkg) const {
    fs::create_directories(root / "etc/apt");
    writeFile(root / "etc/apt/sources.list", source() + "\n");
    fs::create_directories(dpkg);
    writeFile(dpkg / "status", "");
    writeFile(dpkg / "arch", profile_.architecture + "\n");
    const auto policy = root / "usr/sbin/policy-rc.d";
    writeFile(policy, "#!/bin/sh\nexit 101\n");
    fs::permissions(policy, fs::perms::owner_all | fs::perms::group_read | fs::perms::group_exec |
                                fs::perms::others_read | fs::perms::others_exec);
}

void Backend::bootstrapEssential(const fs::path& root, const json& plan) const {
    Args bootstrap{"chroot", root.string(), "dpkg", "--install", "--force-depends"};
    for (const auto& name : essentialNames(plan)) {
        bootstrap.push_back("/var/cache/apt/archives/" + name);
    }
    Command{bootstrap}.run();
}

// Lets apt-get finish the install against the staged cache, with only dpkg
// itself entering the chroot: indexes and hooks stay in the private tree.
void Backend::runInstall(const fs::path& root, const fs::path& dpkg) const {
    Args cmd{
        "apt-get",
        "--no-download",
        "--yes",
        "-o",
        "Dir::State::status=" + (dpkg / "status").string(),
        "-o",
        "Dir::Cache::archives=" + (root / "var/cache/apt/archives").string(),
        "-o",
        "DPkg::Chroot-Directory=" + root.string(),
        "install",
    };
    addTargets(cmd);
    Command{cmd, aptEnv()}.run();
}

// Audits the finished root and strips the caches and logs a clean image
// should not ship.
void Backend::finalizeTarget(const fs::path& root) const {
    const auto audit = Command{{"chroot", root.string(), "dpkg", "--audit"}}.capture();
    if (audit.find_first_not_of(" \r\n\t") != std::string::npos) {
        throw std::runtime_error("dpkg --audit: " + audit);
    }
    Command{{"chroot", root.string(), "apt-get", "check"}}.run();
    Command{{"chroot", root.string(), "apt-get", "clean"}}.run();
    for (const auto& dir : {"var/cache/apt/archives/partial", "var/lib/apt/lists/partial"}) {
        Command{{"chroot", root.string(), "chown", "_apt:root", "/" + std::string(dir)}}.run();
        fs::permissions(root / dir, fs::perms::owner_all);
    }
    for (const auto* file : {
             "var/log/dpkg.log",
             "var/log/alternatives.log",
             "var/cache/ldconfig/aux-cache",
             "var/cache/apt/pkgcache.bin",
             "var/cache/apt/srcpkgcache.bin",
         }) {
        fs::remove(root / file);
    }
}

void Backend::install(const fs::path& root, const json& plan) const {
    if (!root.is_absolute() || fs::equivalent(root, "/") || !work_.is_absolute() ||
        !fs::is_regular_file(work_ / "apt.conf") || plan.at("source") != source()) {
        throw std::runtime_error("Invalid target directory or apt configuration");
    }
    const auto dpkg = root / "var/lib/dpkg";
    prepareTarget(root, dpkg);
    bootstrapEssential(root, plan);
    runInstall(root, dpkg);
    fs::remove(root / "usr/sbin/policy-rc.d");
    fs::copy_file(work_ / "var/lib/apt/extended_states", root / "var/lib/apt/extended_states",
                  fs::copy_options::overwrite_existing);
    if (!fs::is_regular_file(root / fs::path(profile_.keyring).relative_path())) {
        throw std::runtime_error("Target lacks its archive keyring: " + profile_.keyring);
    }
    finalizeTarget(root);
}

void Backend::checkInventory(const fs::path& tsv, const json& plan) {
    Args expected;
    Args installed;
    const auto& packages = plan.at("packages");
    for (auto it = packages.begin(); it != packages.end(); ++it) {
        expected.push_back(inventoryRow(it.key()));
    }
    std::istringstream rows(readFile(tsv));
    std::string line;
    if (!std::getline(rows, line) || line != "package\tversion\tarchitecture") {
        throw std::runtime_error("Invalid package inventory header: " + tsv.string());
    }
    while (std::getline(rows, line)) {
        installed.push_back(line);
    }
    std::ranges::sort(expected);
    std::ranges::sort(installed);
    if (expected != installed) {
        throw std::runtime_error("Installed packages differ from apt plan: " + tsv.string());
    }
}

} // namespace lightroot::apt
