#include "builder/build.hpp"

#include "base/checksum/sha256.hpp"
#include "base/fileio/file.hpp"
#include "base/linux/device_mounts.hpp"
#include "base/linux/root_filesystem.hpp"
#include "base/logging/log.hpp"
#include "base/network/download_cache.hpp"
#include "base/process/command.hpp"
#include "builder/distribution/apt.hpp"
#include "builder/profile.hpp"
#include "rootfs/validate.hpp"

#include <ctime>
#include <fcntl.h>
#include <sys/stat.h>
#include <sys/utsname.h>
#include <unistd.h>

namespace lightroot {
namespace fs = std::filesystem;
using nlohmann::json;

namespace {

std::string now() {
    auto const t = std::time(nullptr);
    std::tm utc{};
    gmtime_r(&t, &utc);
    char buffer[32];
    std::strftime(buffer, sizeof(buffer), "%FT%TZ", &utc);
    return buffer;
}

fs::path temporary(const fs::path& parent, std::string_view prefix) {
    std::string pattern = (parent / (std::string(prefix) + "-XXXXXX")).string();
    if (mkdtemp(pattern.data()) == nullptr) {
        throw std::system_error(errno, std::generic_category(), pattern);
    }
    return pattern;
}

void save(const fs::path& path, const json& value) {
    writeFile(path, value.dump(2) + "\n");
}

json versions() {
    json tools;
    for (const auto* tool : {"apt-get", "dpkg-deb", "tar", "unshare"}) {
        auto const text = Command({tool, "--version"}, {{"LC_ALL", "C"}}).capture();
        tools[tool] = text.substr(0, text.find('\n'));
    }
    return tools;
}

// The exact executable, held open across unshare so that a rebuild replacing
// the binary while apt is downloading cannot change what the child runs. The
// child inherits this descriptor on purpose; the installer closes the rest.
class Executable {
public:
    Executable() : fd_(open("/proc/self/exe", O_PATH)) {}
    ~Executable() {
        if (fd_ >= 0) {
            close(fd_);
        }
    }

    Executable(const Executable&) = delete;
    Executable& operator=(const Executable&) = delete;

    [[nodiscard]] int fd() const noexcept { return fd_; }

private:
    int fd_;
};

// A scratch directory under /tmp that dies with the build.
class Workspace {
public:
    Workspace() : path_(temporary("/tmp", "lightroot")) {}
    ~Workspace() {
        std::error_code ec;
        fs::remove_all(path_, ec);
    }

    Workspace(const Workspace&) = delete;
    Workspace& operator=(const Workspace&) = delete;

    [[nodiscard]] const fs::path& path() const noexcept { return path_; }

private:
    fs::path path_;
};

void launchInstaller(const fs::path& work) {
    const Executable executable;
    if (executable.fd() < 0) {
        throw std::system_error(errno, std::generic_category(), "open executable");
    }
    Command({
                "unshare",
                "--user",
                "--map-auto",
                "--map-root-user",
                "--mount",
                "--pid",
                "--fork",
                "--kill-child",
                "--mount-proc",
                "--net",
                "--ipc",
                "--uts",
                "/proc/self/fd/" + std::to_string(executable.fd()),
                "--worker",
                work.string(),
            })
        .run();
}

} // namespace

// ---------------------------------------------------------------------------
// BuildSession, parent side.

/// State shared by run()'s steps, minus the profile (it lives on the
/// session itself). The work path points into the run's workspace.
struct BuildSession::Context {
    json plan;
    json tools;
    std::string started;
    fs::path work;
    fs::path stage;
};

void BuildSession::checkHostAndProfile(Context& ctx) const {
    utsname system{};
    if (geteuid() == 0 || uname(&system) != 0 ||
        system.machine != rootfs::nativeAptTarget().machine) {
        throw std::runtime_error("Build as an ordinary user on " +
                                 rootfs::nativeAptTarget().machine + " Linux");
    }
    if (!fs::is_regular_file(profile_.keyring)) {
        throw std::runtime_error("Missing keyring: " + profile_.keyring);
    }
    ctx.started = now();
    ctx.tools = versions();
}

void BuildSession::resolveAndDownload(Context& ctx) const {
    log("apt",
        "Resolving " + profile_.name + "/" + profile_.suite + " against an empty status database");
    apt::Backend backend(profile_, ctx.work);
    ctx.plan = backend.plan();
    std::vector<Download> downloads;
    for (const auto& pkg : ctx.plan.at("packages")) {
        downloads.push_back({
            .url = pkg.at(0).get<std::string>(),
            .bytes = pkg.at(1).get<std::uintmax_t>(),
            .digest = pkg.at(2).get<std::string>(),
        });
    }
    DownloadCache(profile_.cache).fetch(downloads);
}

void BuildSession::dispatchWorker(Context& ctx) {
    fs::create_directories(profile_.output.parent_path());
    ctx.stage = temporary(profile_.output.parent_path(), ".lightroot-" + profile_.name);
    log("builder",
        "Installing offline in unshare, temporary log: " + (ctx.stage / "install.log").string());
    // The same TOML text that produced the plan travels to the worker.
    save(ctx.work / "request.json", {
                                        {"stage", ctx.stage},
                                        {"toml", profile_.source},
                                        {"cache", profile_.cache},
                                        {"plan", ctx.plan},
                                    });
    launchInstaller(ctx.work);
}

void BuildSession::verifyStage(const Context& ctx) const {
    log("validator", "Checking archive, executables and installed package inventory");
    const auto archive = ctx.stage / "rootfs.tar";
    auto report = RootfsValidator(profile_.name, profile_.suite, profile_.probe)
                      .validate(archive, ctx.stage / "packages.tsv");
    report["archive"] = "rootfs.tar";
    report["archive_sha256"] = sha256(archive);
    report["archive_bytes"] = fs::file_size(archive);
    save(ctx.stage / "verify.json", report);
    if (!report.at("all_pass").get<bool>()) {
        throw std::runtime_error("Failed checks in " + (ctx.stage / "verify.json").string());
    }
    apt::Backend::checkInventory(ctx.stage / "packages.tsv", ctx.plan);
    json artifacts;
    for (const auto* file :
         {"rootfs.tar", "packages.tsv", "verify.json", "runtime.json", "install.log"}) {
        const auto digest = ctx.stage / file == archive
                                ? report.at("archive_sha256").get<std::string>()
                                : sha256(ctx.stage / file);
        artifacts[file] = {{"bytes", fs::file_size(ctx.stage / file)}, {"sha256", digest}};
    }
    auto include = profile_.include;
    include.push_back(profile_.key_package);
    save(ctx.stage / "build.json", {
                                       {"record_type", "cpp-bootstrap"},
                                       {"backend", "apt"},
                                       {"distro", profile_.name},
                                       {"suite", profile_.suite},
                                       {"architecture", profile_.architecture},
                                       {"variant", "minbase"},
                                       {"mode", "unshare"},
                                       {"include", include},
                                       {"no_man", profile_.no_man},
                                       {"tools", ctx.tools},
                                       {"inputs", ctx.plan},
                                       {"artifacts", artifacts},
                                       {"started_at", ctx.started},
                                       {"finished_at", now()},
                                   });
}

void BuildSession::publish(const Context& ctx) const {
    // Stage on the destination filesystem. Never replace even a concurrently
    // created empty directory.
    if (renameat2(AT_FDCWD, ctx.stage.c_str(), AT_FDCWD, profile_.output.c_str(),
                  RENAME_NOREPLACE) < 0) {
        throw std::system_error(errno, std::generic_category(),
                                "Cannot publish " + profile_.output.string());
    }
    log("builder", "Verified " + profile_.output.string());
}

BuildSession::BuildSession(Profile profile) : profile_(std::move(profile)) {
    if (!profile_.archive.empty()) {
        throw std::invalid_argument("Refusing to build a verify-mode profile: " +
                                    profile_.archive.string());
    }
}

void BuildSession::run() {
    Context ctx;
    // Refuse an existing destination before any apt command runs.
    if (fs::exists(fs::symlink_status(profile_.output))) {
        throw std::runtime_error("Refusing to replace existing output: " +
                                 profile_.output.string());
    }
    checkHostAndProfile(ctx);
    const Workspace workspace;
    ctx.work = workspace.path();
    resolveAndDownload(ctx);
    dispatchWorker(ctx);
    verifyStage(ctx);
    publish(ctx);
}

// ---------------------------------------------------------------------------
// InstallWorker, worker side.

/// The request's fields, unpacked once and shared by the worker's steps.
struct InstallWorker::Context {
    Profile profile;
    json plan;
    fs::path stage;
    fs::path cache;
};

void InstallWorker::prepareEnvironment() {
    if (getpid() != 1 || geteuid() != 0 || !work_.is_absolute()) {
        throw std::runtime_error("The installer requires a private PID and user namespace");
    }
    if (close_range(3, ~0U, 0) < 0) {
        throw std::system_error(errno, std::generic_category(), "close inherited descriptors");
    }
    umask(0022);
    if ((clearenv() != 0) || (setenv("PATH", "/usr/sbin:/usr/bin:/sbin:/bin", 1) != 0) ||
        (setenv("HOME", "/root", 1) != 0) || (setenv("LC_ALL", "C", 1) != 0) ||
        (setenv("DEBIAN_FRONTEND", "noninteractive", 1) != 0)) {
        throw std::runtime_error("Cannot prepare installation environment");
    }
    fs::current_path(work_);
}

void InstallWorker::loadRequest(Context& ctx) {
    const auto request = json::parse(readFile(work_ / "request.json"));
    ctx.plan = request.at("plan");
    ctx.stage = request.at("stage").get<std::string>();
    ctx.cache = request.at("cache").get<std::string>();
    if ((freopen((ctx.stage / "install.log").c_str(), "w", stdout) == nullptr) ||
        dup2(STDOUT_FILENO, STDERR_FILENO) < 0) {
        throw std::runtime_error("Cannot open installation log");
    }
    ctx.profile = Profile::parse(request.at("toml").get<std::string>());
}

void InstallWorker::installOffline(const Context& ctx) const {
    RootFilesystem root(work_ / "root");
    root.mount();
    const apt::Backend backend(ctx.profile, work_);
    backend.extract(root.path(), ctx.cache, ctx.plan);
    // Do not copy private resolver or hostname settings from the build machine.
    writeFile(root.path() / "etc/hostname", "lightroot\n");
    writeFile(root.path() / "etc/fstab", "");
    writeFile(root.path() / "etc/resolv.conf", "");
    {
        DeviceMounts devices(root.path());
        backend.install(root.path(), ctx.plan);
        Command({"chroot", root.path(), "/bin/sh", "-c", ":"}).run();
        json runtime = {
            {"environment", "chroot"},
            {"exit_code", 0},
            {"dpkg_audit_clean", true},
            {"apt_check_passed", true},
        };
        const auto& probe = ctx.profile.probe;
        if (!probe.empty()) {
            runtime["probe"] = probe;
            runtime["probe_version"] =
                Command({"chroot", root.path(), "/usr/bin/" + probe, "--version"}).capture();
        }
        save(ctx.stage / "runtime.json", runtime);
        devices.unmount();
    }
    root.pack(ctx.stage / "rootfs.tar");
}

InstallWorker::InstallWorker(std::filesystem::path work) : work_(std::move(work)) {}

void InstallWorker::run() {
    Context ctx;
    prepareEnvironment();
    loadRequest(ctx);
    installOffline(ctx);
}

} // namespace lightroot
