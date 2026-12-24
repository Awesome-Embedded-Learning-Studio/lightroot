#include "builder/profile_detail.hpp"

#include <limits>
#include <stdexcept>
#include <utility>

namespace lightroot::profile_detail {
namespace fs = std::filesystem;
using std::string;
using std::string_view;

const toml::table& table(const toml::node& node, string_view key) {
    if (const auto* value = node.as_table()) {
        return *value;
    }
    throw std::invalid_argument("Expected a table: " + string(key));
}

const toml::array& items(const toml::table& doc, string_view key) {
    static const toml::array EMPTY;
    if (!doc.contains(key)) {
        return EMPTY;
    }
    if (const auto* values = doc[key].as_array()) {
        return *values;
    }
    throw std::invalid_argument("Expected an array: " + string(key));
}

string text(const toml::node& node, string_view key) {
    auto value = node.value_exact<string>();
    if (!value || value->find_first_not_of(" \t\r\n") == string::npos || value->contains('\0')) {
        throw std::invalid_argument("Expected a nonempty string: " + string(key));
    }
    return *value;
}

string field(const toml::table& doc, string_view key) {
    if (const auto* node = doc.get(key)) {
        return text(*node, key);
    }
    throw std::invalid_argument("Missing field: " + string(key));
}

namespace {
bool flag(const toml::table& doc, string_view key) {
    if (!doc.contains(key)) {
        return false;
    }
    const auto value = doc[key].value_exact<bool>();
    if (!value) {
        throw std::invalid_argument("Expected boolean: " + string(key));
    }
    return *value;
}

unsigned number(const toml::table& doc, string_view key) {
    const auto value = doc[key].value_exact<std::int64_t>();
    if (!value || *value < 0 ||
        std::cmp_greater_equal(*value, std::numeric_limits<std::uint32_t>::max())) {
        throw std::invalid_argument("Invalid nonnegative integer: " + string(key));
    }
    return static_cast<unsigned>(*value);
}
} // namespace

std::optional<unsigned> optionalNumber(const toml::table& doc, string_view key) {
    if (doc.contains(key)) {
        return number(doc, key);
    }
    return std::nullopt;
}

namespace {
std::vector<fs::path> paths(const toml::table& doc, string_view key) {
    std::vector<fs::path> result;
    for (const auto& node : items(doc, key)) {
        fs::path path = text(node, key);
        if (key == "layers") {
            path = fs::absolute(path);
        } else if (!path.is_absolute() || path.lexically_normal().native() != path.native()) {
            throw std::invalid_argument("Invalid guest path: " + path.string());
        }
        result.push_back(std::move(path));
    }
    return result;
}

rootfs::Device device(const toml::table& doc) {
    knownKeys(doc, "device");
    const auto type = field(doc, "type");
    if (type != "char" && type != "block") {
        throw std::invalid_argument("Expected device type char or block");
    }
    return {.path = field(doc, "path"),
            .block = type == "block",
            .major_number = number(doc, "major"),
            .minor_number = number(doc, "minor"),
            .uid = optionalNumber(doc, "uid").value_or(0),
            .gid = optionalNumber(doc, "gid").value_or(0),
            .mode = optionalNumber(doc, "mode").value_or(0600),
            .start = optionalNumber(doc, "start"),
            .count = optionalNumber(doc, "count").value_or(1),
            .step = optionalNumber(doc, "step").value_or(1)};
}

rootfs::Permissions permissions(const toml::table& doc) {
    knownKeys(doc, "permission");
    if (!doc.contains("mode") && !doc.contains("uid") && !doc.contains("gid")) {
        throw std::invalid_argument("Expected mode, uid or gid in assemble.permissions");
    }
    return {.path = field(doc, "path"),
            .uid = optionalNumber(doc, "uid"),
            .gid = optionalNumber(doc, "gid"),
            .mode = optionalNumber(doc, "mode"),
            .recursive = flag(doc, "recursive")};
}
} // namespace

AssemblyProfile parseAssembly(const toml::table& doc) {
    knownKeys(doc, "assembly_profile");
    const auto& input = table(doc.at("assemble"), "assemble");
    knownKeys(input, "assemble");
    AssemblyProfile result;
    result.output = resolvedPath(input, "output", "assemble");
    result.export_directory = flag(input, "export_directory");
    result.required = paths(input, "required");
    result.elf.programs = paths(input, "programs");
    result.elf.static_programs = paths(input, "static_programs");
    if (const auto* node = doc.get("target")) {
        const auto& target = table(*node, "target");
        knownKeys(target, "target");
        result.elf.architecture = field(target, "architecture");
        result.elf.library_dirs = paths(target, "library_dirs");
    } else if (!result.elf.programs.empty() || !result.elf.static_programs.empty()) {
        throw std::invalid_argument("ELF checks require target.architecture");
    }
    if (const auto* node = doc.get("native")) {
        result.native = parseNative(table(*node, "native"), result.output, result.elf.architecture);
    }
    if (const auto* node = doc.get("hooks")) {
        const auto& hooks = table(*node, "hooks");
        knownKeys(hooks, "hooks");
        if (const auto* overlay = hooks.get("overlay")) {
            result.overlay = parseHook(table(*overlay, "hooks.overlay"));
        }
        if (const auto* post = hooks.get("post_image")) {
            if (!doc.contains("ext2")) {
                throw std::invalid_argument("hooks.post_image requires an image");
            }
            result.post_image = parseHook(table(*post, "hooks.post_image"));
        }
    }
    auto& spec = result.inputs;
    if (input.contains("base_archive")) {
        spec.base_archive = resolvedPath(input, "base_archive", "assemble");
    }
    spec.layers = paths(input, "layers");
    spec.directories = paths(input, "directories");
    if (const auto* files = input.get("files")) {
        for (const auto& [path, source] : table(*files, "files")) {
            spec.files.emplace(path.str(), fs::absolute(text(source, "files")));
        }
    }
    if (spec.base_archive.empty() && spec.layers.empty() && spec.files.empty() && !result.native &&
        !result.overlay) {
        throw std::invalid_argument(
            "Expected a base archive, layers, files, packages or an overlay");
    }
    if (const auto* links = input.get("links")) {
        for (const auto& [path, target] : table(*links, "links")) {
            if (spec.files.contains(path.str())) {
                throw std::invalid_argument("File and link share path: " + string(path.str()));
            }
            spec.links.emplace(path.str(), text(target, "links"));
        }
    }
    for (const auto& node : items(input, "devices")) {
        spec.devices.push_back(device(table(node, "devices")));
    }
    for (const auto& node : items(input, "permissions")) {
        spec.permissions.push_back(permissions(table(node, "permissions")));
    }
    if (const auto* node = doc.get("ext2")) {
        const auto& opts = table(*node, "ext2");
        knownKeys(opts, "ext2");
        result.ext2 = image::Ext2Options{
            .size_mib = number(opts, "size_mib"),
            .inodes = number(opts, "inodes"),
            .block_size = optionalNumber(opts, "block_size").value_or(0),
            .features = opts.contains("features") ? field(opts, "features") : ""};
    }
    return result;
}
} // namespace lightroot::profile_detail
