#include "builder/profile_detail.hpp"
#include "profile_fields.hpp"
#include "rootfs/debian_target.hpp"

#include <algorithm>
#include <cctype>
#include <filesystem>
#include <regex>
#include <stdexcept>
#include <string_view>

namespace lightroot {
namespace fs = std::filesystem;
namespace profile_detail {

// Only the field names are shared here. Each parser checks its own values.
void knownKeys(const toml::table& table, std::string_view rule) {
    static const auto FIELDS = toml::parse(profileFields());
    const auto* allowed = FIELDS["tables"][rule].as_table();
    if (allowed == nullptr) {
        throw std::logic_error("Missing config field rule: " + std::string(rule));
    }
    for (const auto& [key, value] : table) {
        if (!allowed->contains(key.str())) {
            throw std::invalid_argument("Unknown config key: " + std::string(key.str()) + " (" +
                                        std::string(rule) + ")");
        }
    }
}

// Resolve host paths against the caller's working directory without folding
// '..' across symlinks. Guest paths are checked separately by the assembler.
fs::path resolvedPath(const toml::table& table, std::string_view key, std::string_view section) {
    auto value = table[key].value_exact<std::string>();
    if (!value || value->empty() || value->contains('\0') ||
        value->find_first_not_of(" \t\r\n") == std::string::npos) {
        throw std::invalid_argument("Expected a non-empty string: " + std::string(section) + "." +
                                    std::string(key));
    }
    fs::path path = fs::absolute(*value);
    while (path != path.root_path() && (path.filename().empty() || path.filename() == ".")) {
        path = path.parent_path();
    }
    return path;
}
} // namespace profile_detail
namespace {
using profile_detail::knownKeys;
using profile_detail::resolvedPath;

// std::regex is expensive to build; both patterns live for the whole process.
const std::regex MIRROR_URL(R"(https://[A-Za-z0-9.-]+(:[0-9]+)?(/[A-Za-z0-9._~-]+)*/?)");
const std::regex PACKAGE_NAME("[a-z0-9][a-z0-9+.-]*[a-z0-9.]");

std::string distributionField(const toml::table& dist, std::string_view key) {
    auto value = dist[key].value_exact<std::string>();
    if (!value || value->empty()) {
        throw std::invalid_argument("Expected string: distribution." + std::string(key));
    }
    return *value;
}

// Judges the cache placement on lexically-normalized copies; the stored
// values are never normalized, so ".." keeps its symlink semantics. Whole
// components are compared, so a sibling directory never counts as inside.
const char* cacheError(const fs::path& cache, const fs::path& output) {
    const fs::path inner = cache.lexically_normal();
    const fs::path outer = output.lexically_normal();
    if (inner == outer) {
        return "build.cache must differ from build.output";
    }
    if (std::distance(inner.begin(), inner.end()) > std::distance(outer.begin(), outer.end()) &&
        std::equal(outer.begin(), outer.end(), inner.begin())) {
        return "build.cache must not be inside build.output";
    }
    return nullptr;
}

// Holds the parsed TOML and the Profile under construction; each section
// has one member, all error messages and check order preserved.
class ProfileParser {
public:
    ProfileParser(std::string_view source, const toml::table& doc) : doc_(doc) {
        profile_.source = source;
    }

    Profile parse() {
        knownKeys(doc_, "apt_profile");
        const auto* dist = doc_["distribution"].as_table();
        const auto* packages = doc_["packages"].as_table();
        if ((dist == nullptr) || (packages == nullptr)) {
            throw std::invalid_argument("Expected [distribution] and [packages]");
        }
        checkKeys(*dist, *packages);
        parseDistribution(*dist);
        parsePackages(*packages);
        if (doc_.contains("trim")) {
            const auto* trim = doc_["trim"].as_table();
            if (trim == nullptr) {
                throw std::invalid_argument("Expected [trim] table");
            }
            parseTrim(*trim);
        }
        parseMode();
        return std::move(profile_);
    }

private:
    // Both sections reject unknown keys before any field is processed.
    static void checkKeys(const toml::table& dist, const toml::table& packages) {
        knownKeys(dist, "distribution");
        knownKeys(packages, "packages");
    }

    // Identity fields plus the archive keyring the known name/suite pair
    // implies, and a single-URL HTTPS mirror without the trailing slash.
    void parseDistribution(const toml::table& dist) {
        profile_.architecture = distributionField(dist, "architecture");
        if (distributionField(dist, "backend") != "apt" ||
            profile_.architecture != rootfs::nativeAptTarget().architecture) {
            throw std::invalid_argument("Only apt on " + rootfs::nativeAptTarget().architecture +
                                        " is supported");
        }
        profile_.name = distributionField(dist, "name");
        profile_.suite = distributionField(dist, "suite");
        if (profile_.name == "debian" && profile_.suite == "trixie") {
            profile_.key_package = "debian-archive-keyring";
        } else if (profile_.name == "ubuntu" && profile_.suite == "noble") {
            profile_.key_package = "ubuntu-keyring";
        } else {
            throw std::invalid_argument("Expected debian/trixie or ubuntu/noble");
        }
        profile_.keyring = "/usr/share/keyrings/" + profile_.name + "-archive-keyring.gpg";
        profile_.mirror = distributionField(dist, "mirror");
        if (!std::regex_match(profile_.mirror, MIRROR_URL)) {
            throw std::invalid_argument("Expected a single HTTPS URL in distribution.mirror");
        }
        if (profile_.mirror.back() == '/') {
            profile_.mirror.pop_back();
        }
    }

    // The installer adds the keyring separately. A probe must name one of
    // the explicitly selected packages, never a path or a command line.
    void parsePackages(const toml::table& packages) {
        const auto* include = packages["include"].as_array();
        if (include == nullptr) {
            throw std::invalid_argument("Expected packages.include array");
        }
        for (const auto& item : *include) {
            auto name = item.value_exact<std::string>();
            if (!name || !std::regex_match(*name, PACKAGE_NAME)) {
                throw std::invalid_argument("Invalid package name in packages.include");
            }
            if (*name != profile_.key_package &&
                std::ranges::find(profile_.include, *name) == profile_.include.end()) {
                profile_.include.push_back(*name);
            }
        }
        if (packages.contains("probe")) {
            const auto probe = packages["probe"].value_exact<std::string>();
            if (!probe || !std::regex_match(*probe, PACKAGE_NAME)) {
                throw std::invalid_argument("Invalid package name in packages.probe");
            }
            if (std::ranges::find(profile_.include, *probe) == profile_.include.end()) {
                throw std::invalid_argument("packages.probe must be in packages.include");
            }
            profile_.probe = *probe;
        }
    }

    // The only knob is man_pages, false meaning strip them.
    void parseTrim(const toml::table& trim) {
        knownKeys(trim, "trim");
        auto enabled = trim["man_pages"].value_exact<bool>();
        if (!enabled) {
            throw std::invalid_argument("Expected boolean trim.man_pages");
        }
        profile_.no_man = !*enabled;
    }

    // Reads an optional path, falling back to the caller's default.
    fs::path optionalPath(const toml::table& table, std::string_view key, std::string_view section,
                          const fs::path& fallback) {
        return table.contains(key) ? resolvedPath(table, key, section) : fallback;
    }

    // Exactly one of [build] and [verify]; absent tables mean a build with
    // default output and a cache beside it, verify adds a required archive.
    void parseMode() {
        const bool verify = doc_.contains("verify");
        if (verify && doc_.contains("build")) {
            throw std::invalid_argument("[build] and [verify] are mutually exclusive");
        }
        const std::string section = verify ? "verify" : "build";
        const toml::table absent;
        const toml::table* table = doc_[section].as_table();
        if (table == nullptr && doc_.contains(section)) {
            throw std::invalid_argument("Expected [" + section + "] table");
        }
        table = table != nullptr ? table : &absent;
        knownKeys(*table, section);
        const std::string stem = profile_.name + "-" + profile_.suite + "-" +
                                 profile_.architecture + (verify ? "-verify" : "");
        profile_.output =
            optionalPath(*table, "output", section, fs::absolute(fs::path("out") / stem));
        if (verify) {
            profile_.archive = resolvedPath(*table, "archive", section);
            return;
        }
        profile_.cache = optionalPath(*table, "cache", section,
                                      profile_.output.parent_path() / ".lightroot-cache");
        if (const char* error = cacheError(profile_.cache, profile_.output)) {
            throw std::invalid_argument(error);
        }
    }

    const toml::table& doc_;
    Profile profile_;
};

} // namespace

Profile Profile::parse(std::string_view source) {
    return ProfileParser(source, toml::parse(source)).parse();
}

TaskProfile parseTask(std::string_view source) {
    const auto doc = toml::parse(source);
    if (doc.contains("assemble")) {
        return profile_detail::parseAssembly(doc);
    }
    return ProfileParser(source, doc).parse();
}

} // namespace lightroot
