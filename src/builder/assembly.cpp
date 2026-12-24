#include "builder/assembly.hpp"

#include "base/checksum/sha256.hpp"
#include "base/fileio/file.hpp"
#include "base/logging/log.hpp"
#include "builder/native/package_builder.hpp"
#include "builder/native/sdk.hpp"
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
    const auto& base = profile.inputs.base_archive;
    if (!base.empty() &&
        (!fs::is_regular_file(fs::symlink_status(base)) || within(base, profile.output))) {
        throw std::invalid_argument("Missing or overlapping base archive: " + base.string());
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
    if (profile.native) {
        for (const auto& pkg : profile.native->packages) {
            const auto& local = pkg.source.local;
            if (!local.empty() &&
                (within(profile.output, local) || within(profile.native->cache, local))) {
                throw std::invalid_argument("Output or cache inside local package: " +
                                            local.string());
            }
        }
    }
}

void recordInputs(json& record, const AssemblyProfile& profile) {
    if (profile.native) {
        auto& packages = record["packages"] = json::array();
        for (const auto& pkg : profile.native->packages) {
            json entry{{"name", pkg.name},
                       {"version", pkg.version},
                       {"host", pkg.host},
                       {"staging", pkg.staging},
                       {"preserve_existing", pkg.preserve_existing},
                       {"recipe", pkg.input.recipe},
                       {"recipe_sha256", sha256(pkg.input.recipe)}};
            if (pkg.source.local.empty()) {
                entry["source_sha256"] = pkg.source.download.digest;
            } else {
                auto& files = entry["local_files"] = json::object();
                for (const auto& file : fs::recursive_directory_iterator(pkg.source.local)) {
                    const auto status = file.symlink_status();
                    if (fs::is_regular_file(status)) {
                        files[file.path().lexically_relative(pkg.source.local).string()] =
                            sha256(file.path());
                    } else if (!fs::is_directory(status)) {
                        throw std::invalid_argument("Invalid local source entry: " +
                                                    file.path().string());
                    }
                }
            }
            auto& patches = entry["patches"] = json::array();
            for (const auto& patch : pkg.patches) {
                patches.push_back({{"path", patch}, {"sha256", sha256(patch)}});
            }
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
        const auto results = buildNative(*profile.native, arch, work, inputs.layers);
        if (profile.native->package_cache) {
            for (auto& entry : record.at("packages")) {
                const auto& result = results.packages.at(entry.at("name").get<std::string>());
                entry["cache_hit"] = result.hit;
                entry["cache_key"] = result.key;
            }
            if (profile.native->toolchain) {
                record["toolchain"]["runtime_cache_hit"] = results.runtime.hit;
                record["toolchain"]["runtime_cache_key"] = results.runtime.key;
            }
        }
        for (const auto& pkg : profile.native->packages) {
            if (pkg.preserve_existing) {
                inputs.preserve_existing_layers.insert(work / "packages" / pkg.name);
            }
        }
    }
    if (profile.overlay) {
        const auto directory = work / "overlay";
        profile.overlay->run(directory, work, arch);
        inputs.layers.push_back(directory);
    }
    if (!inputs.base_archive.empty()) {
        fs::create_directory(work / "base");
        record["base_archive"] = artifact(inputs.base_archive);
    }
    const auto tree = rootfs::assemble(inputs, work / "base");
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
    if (profile.export_directory) {
        const auto info = rootfs::exportDirectory(tree, output / "rootfs");
        artifacts["rootfs"] = {{"type", "directory"},
                               {"entries", tree.size() - info.skipped_devices},
                               {"ownership_preserved", info.ownership_preserved},
                               {"skipped_devices", info.skipped_devices},
                               {"stripped_setid", info.stripped_setid}};
    }
    record["entries"] = tree.size();
    if (profile.native && profile.native->export_sdk) {
        log("sdk", "Exporting the cross-development kit");
        exportSdk(*profile.native, work, output, record);
        artifacts["sdk/sdk.json"] = artifact(output / "sdk/sdk.json");
        if (profile.native->sdk_archive) {
            artifacts["sdk.tar.gz"] = artifact(output / "sdk.tar.gz");
        }
    }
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
