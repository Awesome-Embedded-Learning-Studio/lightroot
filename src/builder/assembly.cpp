#include "builder/assembly.hpp"

#include "base/checksum/sha256.hpp"
#include "base/fileio/file.hpp"
#include "base/logging/log.hpp"
#include "builder/native/package_builder.hpp"
#include "rootfs/validate.hpp"

#include <cstdio>
#include <cstdlib>
#include <fcntl.h>
#include <stdexcept>
#include <system_error>

namespace lightroot {
namespace {
namespace fs = std::filesystem;
using nlohmann::json;

/// Only the artifacts subdirectory is published. SDKs and build trees remain private.
class AssemblyWorkspace {
public:
    explicit AssemblyWorkspace(const fs::path& destination) : destination_(destination) {
        fs::create_directories(destination.parent_path());
        std::string pattern =
            (fs::canonical(destination.parent_path()) / ".lightroot-XXXXXX").string();
        if (mkdtemp(pattern.data()) == nullptr) {
            throw std::system_error(errno, std::generic_category(), "Cannot stage rootfs");
        }
        stage_ = std::move(pattern);
    }
    AssemblyWorkspace(const AssemblyWorkspace&) = delete;
    AssemblyWorkspace& operator=(const AssemblyWorkspace&) = delete;
    ~AssemblyWorkspace() {
        std::error_code ec;
        fs::remove_all(stage_, ec);
    }
    [[nodiscard]] fs::path work() const { return stage_ / "work"; }
    [[nodiscard]] fs::path artifacts() const { return stage_ / "artifacts"; }
    void publish() {
        if (renameat2(AT_FDCWD, artifacts().c_str(), AT_FDCWD, destination_.c_str(),
                      RENAME_NOREPLACE) < 0) {
            throw std::system_error(errno, std::generic_category(),
                                    "Cannot publish " + destination_.string());
        }
    }

private:
    fs::path destination_, stage_;
};

json artifact(const fs::path& path) {
    return {{"bytes", fs::file_size(path)}, {"sha256", sha256(path)}};
}

bool within(const fs::path& child, const fs::path& parent) {
    const auto relative =
        fs::weakly_canonical(child).lexically_relative(fs::weakly_canonical(parent));
    return !relative.empty() && *relative.begin() != "..";
}

void checkLocations(const AssemblyProfile& profile) {
    if (fs::exists(fs::symlink_status(profile.output))) {
        throw std::runtime_error("Refusing to replace existing output: " + profile.output.string());
    }
    // An output must never become part of an input, even through a parent symlink.
    for (const auto& layer : profile.inputs.layers) {
        if (!fs::is_directory(fs::symlink_status(layer)) || within(profile.output, layer) ||
            (profile.native && within(profile.native->cache, layer))) {
            throw std::invalid_argument("Missing or overlapping source layer: " + layer.string());
        }
    }
    if (profile.native && within(profile.native->cache, profile.output)) {
        throw std::invalid_argument("native.cache must be outside the output directory");
    }
}

void recordInputs(json& record, const AssemblyProfile& profile) {
    if (profile.native) {
        auto& packages = record["packages"] = json::array();
        for (const auto& pkg : profile.native->packages) {
            json entry{{"name", pkg.name},
                       {"version", pkg.version},
                       {"source_sha256", pkg.source.download.digest},
                       {"recipe", pkg.input.recipe},
                       {"recipe_sha256", sha256(pkg.input.recipe)}};
            if (!pkg.input.config.empty()) {
                entry["config_sha256"] = sha256(pkg.input.config);
            }
            packages.push_back(std::move(entry));
        }
        if (profile.native->toolchain) {
            const auto& sdk = *profile.native->toolchain;
            record["toolchain"] = {{"recipe", sdk.input.recipe},
                                   {"recipe_sha256", sha256(sdk.input.recipe)},
                                   {"source_sha256", sdk.source.download.digest}};
        }
    }
    if (profile.overlay) {
        record["overlay_script"] = artifact(profile.overlay->script);
    }
    if (profile.post_image) {
        record["image_script"] = artifact(profile.post_image->script);
    }
}

void assembleInto(const AssemblyProfile& profile, const fs::path& output, const fs::path& work) {
    auto inputs = profile.inputs;
    const auto& arch = profile.elf.architecture;
    json record{{"backend", profile.native ? "native" : "assemble"},
                {"architecture", arch},
                {"layers", inputs.layers}};
    recordInputs(record, profile);
    if (profile.native) {
        buildNative(*profile.native, arch, work, inputs.layers);
    }
    if (profile.overlay) {
        const auto directory = work / "overlay";
        profile.overlay->run(directory, work, arch);
        inputs.layers.push_back(directory);
    }
    const auto tree = rootfs::assemble(inputs);
    const auto archive = output / "rootfs.tar";
    log("assemble", "Writing " + std::to_string(tree.size()) + " entries to rootfs.tar");
    rootfs::writeArchive(tree, archive);
    auto report = lightroot::validateAssembly(archive, tree, profile.required, profile.elf);
    if (!report.at("all_pass").get<bool>()) {
        throw std::runtime_error("Rootfs verification failed: " + report.at("checks").dump());
    }
    json artifacts;
    artifacts["rootfs.tar"] = artifact(archive);
    report["archive"] = "rootfs.tar";
    report["archive_bytes"] = artifacts["rootfs.tar"]["bytes"];
    report["archive_sha256"] = artifacts["rootfs.tar"]["sha256"];
    writeFile(output / "verify.json", report.dump(2) + "\n");
    artifacts["verify.json"] = artifact(output / "verify.json");
    if (profile.ext2) {
        const auto image_path = output / "rootfs.ext2";
        std::function<void(const fs::path&)> postprocess;
        if (profile.post_image) {
            postprocess = [&](const fs::path& path) { profile.post_image->run(path, work, arch); };
        }
        image::createExt2(archive, image_path, *profile.ext2, postprocess);
        artifacts["rootfs.ext2"] = artifact(image_path);
    }
    record["entries"] = tree.size();
    record["artifacts"] = std::move(artifacts);
    writeFile(output / "build.json", record.dump(2) + "\n");
}
} // namespace

void runAssembly(const AssemblyProfile& profile) {
    checkLocations(profile);
    AssemblyWorkspace workspace(profile.output);
    fs::create_directory(workspace.work());
    fs::create_directory(workspace.artifacts());
    fs::permissions(workspace.artifacts(), fs::perms::owner_all);
    assembleInto(profile, workspace.artifacts(), workspace.work());
    workspace.publish();
    log("assemble", "Verified " + profile.output.string());
}
} // namespace lightroot
