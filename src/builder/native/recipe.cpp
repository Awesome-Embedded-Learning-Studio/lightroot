#include "builder/profile_detail.hpp"

#include <stdexcept>

namespace lightroot::profile_detail {
namespace {
namespace fs = std::filesystem;
using std::string;
using std::string_view;

const toml::table& section(const toml::table& doc, string_view key) {
    if (const auto* node = doc.get(key)) {
        return table(*node, key);
    }
    throw std::invalid_argument("Missing recipe section: " + string(key));
}

Args strings(const toml::table& doc, string_view key) {
    Args result;
    for (const auto& node : items(doc, key)) {
        result.push_back(text(node, key));
    }
    return result;
}

bool enabled(const toml::table& doc, string_view key) {
    if (!doc.contains(key)) {
        return false;
    }
    const auto value = doc[key].value_exact<bool>();
    if (!value) {
        throw std::invalid_argument("Expected boolean: " + string(key));
    }
    return *value;
}

// A flat argv remains a single command. No shell parsing in either form.
std::vector<Args> commands(const toml::table& spec, string_view key) {
    if (!spec.contains(key)) {
        return {};
    }
    const auto& values = items(spec, key);
    if (values.empty()) {
        throw std::invalid_argument("Empty command: " + string(key));
    }
    if (values.front().is_string()) {
        return {strings(spec, key)};
    }
    std::vector<Args> result;
    for (const auto& node : values) {
        const auto* args = node.as_array();
        if (!args || args->empty()) {
            throw std::invalid_argument("Expected nonempty argv in " + string(key));
        }
        auto& command = result.emplace_back();
        for (const auto& arg : *args) {
            command.push_back(text(arg, key));
        }
    }
    return result;
}

fs::path relativePath(const toml::table& doc, string_view key) {
    fs::path path = field(doc, key);
    if (path.is_absolute() || path.lexically_normal() != path || *path.begin() == ".." ||
        !path.has_filename() || path == ".") {
        throw std::invalid_argument("Expected a relative path within the source: " + string(key));
    }
    return path;
}

RecipeInput input(const toml::table& doc, string_view rule) {
    knownKeys(doc, rule);
    RecipeInput result;
    result.recipe = resolvedPath(doc, "recipe", "native");
    if (doc.contains("archive")) {
        if (doc.contains("archive_dir")) {
            throw std::invalid_argument("Choose archive or archive_dir, not both");
        }
        result.archive = resolvedPath(doc, "archive", "native");
    }
    if (doc.contains("config")) {
        result.config = resolvedPath(doc, "config", "native");
        if (!fs::is_regular_file(result.config)) {
            throw std::invalid_argument("Invalid package configuration: " + result.config.string());
        }
    }
    return result;
}

Source source(const toml::table& doc, const toml::table& selection, RecipeInput& input) {
    knownKeys(doc, "source");
    if (doc.contains("local")) {
        if (doc.size() != 1 || selection.contains("archive") || selection.contains("archive_dir")) {
            throw std::invalid_argument("Do not combine source.local and archive fields");
        }
        auto root = input.recipe.parent_path();
        for (const auto& part : relativePath(doc, "local")) {
            root /= part;
            if (!fs::is_directory(fs::symlink_status(root))) {
                throw std::invalid_argument("Expected local source directory: " + root.string());
            }
        }
        Source local;
        local.local = root;
        return local;
    }
    const auto size = doc["bytes"].value_exact<std::int64_t>();
    if (!size || *size <= 0) {
        throw std::invalid_argument("Expected positive source.bytes");
    }
    constexpr string_view SCHEME = "https://";
    const auto url = doc.contains("url") ? field(doc, "url") : "";
    if (!url.empty() && !url.starts_with(SCHEME)) {
        throw std::invalid_argument("Only HTTPS downloads are supported");
    }
    if (selection.contains("archive_dir")) {
        // A board can point at a local mirror without repeating a recipe's release name.
        const auto path = url.substr(0, url.find_first_of("?#"));
        const auto name = fs::path(path).filename();
        if (path.find('/', SCHEME.size()) == string::npos || name.empty() || name == "." ||
            name == "..") {
            throw std::invalid_argument("archive_dir requires a source URL with a filename");
        }
        input.archive = resolvedPath(selection, "archive_dir", "native") / name;
    }
    const bool file = doc.contains("filename");
    if (file == doc.contains("directory")) {
        throw std::invalid_argument("Specify exactly one source.directory or source.filename");
    }
    const auto name = relativePath(doc, file ? "filename" : "directory");
    if (name.has_parent_path()) {
        throw std::invalid_argument("Expected a single source name");
    }
    return {.download = {.url = url,
                         .bytes = static_cast<std::uintmax_t>(*size),
                         .digest = field(doc, "sha256")},
            .directory = file ? fs::path{} : name,
            .filename = file ? name : fs::path{},
            .local = {}};
}

Package package(const toml::table& selection) {
    Package pkg;
    pkg.input = input(selection, "package_input");
    const auto doc = toml::parse_file(pkg.input.recipe.string());
    knownKeys(doc, "package_recipe");
    pkg.source = source(section(doc, "source"), selection, pkg.input);
    const auto& spec = section(doc, "package");
    knownKeys(spec, "package");
    pkg.name = field(spec, "name");
    if (pkg.name.front() == '.' ||
        pkg.name.find_first_not_of(
            "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-_.+") != string::npos) {
        throw std::invalid_argument("Invalid package name: " + pkg.name);
    }
    pkg.version = field(spec, "version");
    pkg.depends = strings(spec, "depends");
    pkg.host = enabled(spec, "host");
    pkg.staging = enabled(spec, "staging");
    pkg.autotools = enabled(spec, "autotools");
    pkg.cmake = enabled(spec, "cmake");
    pkg.strip = enabled(spec, "strip");
    pkg.preserve_existing = enabled(spec, "preserve_existing");
    if (spec.contains("runtime_files")) {
        pkg.runtime_files = strings(spec, "runtime_files");
        if (!pkg.staging || pkg.runtime_files.empty()) {
            throw std::invalid_argument("runtime_files requires staging and a nonempty selection");
        }
        for (const auto& glob : pkg.runtime_files) {
            const fs::path path(glob);
            if (path.is_absolute() || path.lexically_normal().native() != glob ||
                *path.begin() == ".." || !path.has_filename() || path == ".") {
                throw std::invalid_argument("Invalid runtime pattern: " + glob);
            }
        }
    }
    for (const auto& patch : strings(spec, "patches")) {
        const fs::path path(patch);
        if (path.is_absolute() || path.lexically_normal() != path || *path.begin() == ".." ||
            !fs::is_regular_file(pkg.input.recipe.parent_path() / path)) {
            throw std::invalid_argument("Invalid package patch: " + patch);
        }
        pkg.patches.push_back(pkg.input.recipe.parent_path() / path);
    }
    pkg.prepare = commands(spec, "prepare");
    pkg.configure_args = strings(spec, "configure_args");
    pkg.configure = commands(spec, "configure");
    pkg.build = commands(spec, "build");
    pkg.install = commands(spec, "install");
    pkg.post_install = commands(spec, "post_install");
    if (pkg.host && (pkg.staging || pkg.strip)) {
        throw std::invalid_argument("Host package cannot use target staging or strip: " + pkg.name);
    }
    if (pkg.autotools && pkg.cmake) {
        throw std::invalid_argument("Choose either autotools or cmake: " + pkg.name);
    }
    const bool managed = pkg.autotools || pkg.cmake;
    if (managed ? spec.contains("configure") : spec.contains("configure_args")) {
        throw std::invalid_argument(
            "Use configure_args for Autotools/CMake or configure for custom recipes");
    }
    if (!managed && pkg.install.empty()) {
        throw std::invalid_argument("Missing install command for " + pkg.name);
    }
    return pkg;
}

Toolchain toolchain(const toml::table& selection) {
    Toolchain sdk;
    sdk.input = input(selection, "sdk_input");
    const auto doc = toml::parse_file(sdk.input.recipe.string());
    knownKeys(doc, "sdk_recipe");
    sdk.source = source(section(doc, "source"), selection, sdk.input);
    if (!sdk.source.filename.empty() || !sdk.source.local.empty()) {
        throw std::invalid_argument("Toolchain requires a source archive");
    }
    const auto& spec = section(doc, "toolchain");
    knownKeys(spec, "toolchain");
    sdk.architecture = field(spec, "architecture");
    sdk.cross_prefix = relativePath(spec, "cross_prefix").string();
    sdk.sysroot = relativePath(spec, "sysroot").string();
    sdk.cflags = strings(spec, "cflags");
    if (doc.contains("runtime")) {
        const auto& runtime = section(doc, "runtime");
        knownKeys(runtime, "runtime");
        sdk.runtime_files = strings(runtime, "files");
        sdk.exclude = strings(runtime, "exclude");
        sdk.strip = enabled(runtime, "strip");
        if (runtime.contains("links")) {
            for (const auto& [name, target] : section(runtime, "links")) {
                const fs::path guest(name.str());
                if (!guest.is_absolute() || !guest.has_filename() ||
                    guest.native().contains('\0') ||
                    guest.lexically_normal().native() != guest.native()) {
                    throw std::invalid_argument("Invalid runtime link: " + guest.string());
                }
                sdk.links.emplace(guest, text(target, "links"));
            }
        }
    }
    return sdk;
}
} // namespace

NativeProfile parseNative(const toml::table& doc, const fs::path& output,
                          const string& architecture) {
    knownKeys(doc, "native");
    NativeProfile native;
    native.cache = doc.contains("cache") ? resolvedPath(doc, "cache", "native")
                                          : output.parent_path() / ".lightroot-cache";
    native.package_cache = enabled(doc, "package_cache");
    native.export_sdk = enabled(doc, "export_sdk");
    native.sdk_archive = enabled(doc, "sdk_archive");
    if (native.export_sdk && !doc.contains("toolchain")) {
        throw std::invalid_argument("native.export_sdk requires a toolchain");
    }
    if (native.sdk_archive && !native.export_sdk) {
        throw std::invalid_argument("native.sdk_archive requires export_sdk");
    }
    native.jobs = optionalNumber(doc, "jobs").value_or(1);
    if (native.jobs == 0) {
        throw std::invalid_argument("native.jobs must be positive");
    }
    if (doc.contains("toolchain")) {
        native.toolchain = toolchain(section(doc, "toolchain"));
        if (native.toolchain->architecture != architecture) {
            throw std::invalid_argument("Toolchain does not match target.architecture");
        }
    }
    for (const auto& node : items(doc, "packages")) {
        native.packages.push_back(package(table(node, "packages")));
    }
    if (native.packages.empty() && !native.toolchain) {
        throw std::invalid_argument("Expected a native package or toolchain");
    }
    return native;
}

Hook parseHook(const toml::table& doc) {
    knownKeys(doc, "hook");
    Hook hook;
    hook.script = resolvedPath(doc, "script", "hooks");
    if (!fs::is_regular_file(hook.script)) {
        throw std::invalid_argument("Missing hook script: " + hook.script.string());
    }
    hook.interpreter = strings(doc, "interpreter");
    if (doc.contains("inputs")) {
        for (const auto& [name, node] : section(doc, "inputs")) {
            if (name.str().empty() ||
                name.str().find_first_not_of("ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_") !=
                    string_view::npos) {
                throw std::invalid_argument("Invalid hook input variable: " + string(name.str()));
            }
            hook.inputs.emplace(name.str(), fs::absolute(text(node, "hooks.inputs")).string());
        }
    }
    return hook;
}
} // namespace lightroot::profile_detail
