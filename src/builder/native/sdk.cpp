#include "builder/native/sdk.hpp"

#include "base/fileio/file.hpp"
#include <nlohmann/json.hpp>

#include <sstream>
#include <stdexcept>

namespace lightroot {
namespace {
namespace fs = std::filesystem;
using nlohmann::json;
using std::string;

// Resolve guest absolute links against their own prefix, never the build computer's root.
// Re-emitting a normalized relative path keeps all ascents before any symlink component.
fs::path relativeLink(const fs::path& name, const fs::path& link) {
    const auto parent = name.parent_path();
    const auto target =
        (link.is_absolute() ? link.relative_path() : parent / link).lexically_normal();
    if (target.empty() || *target.begin() == "..") {
        throw std::runtime_error("Escaping SDK link: " + name.string());
    }
    return target.lexically_relative(parent);
}

// Qt hard-codes the original host prefix here, even for a relocatable installation.
// Replace the assignments, not the build path: a cached package may come from a different build.
string qtDependencies(const fs::path& source) {
    std::istringstream input(readFile(source));
    string result;
    for (string line; std::getline(input, line);) {
        if (line.starts_with("set(__qt_platform_initial_qt_host_path ")) {
            line = R"(set(__qt_platform_initial_qt_host_path "${QT_HOST_PATH}"))";
        } else if (line.starts_with("set(__qt_platform_initial_qt_host_path_cmake_dir ")) {
            line =
                R"(set(__qt_platform_initial_qt_host_path_cmake_dir "${QT_HOST_PATH_CMAKE_DIR}"))";
        }
        result += line + '\n';
    }
    return result;
}

bool omit(const fs::path& tree, const fs::path& name) {
    if (tree == "toolchain") {
        return false;
    }
    // qmake wrappers, build internals and the Qt chainloader refer to private build trees.
    // Keep mkspecs headers, which are part of Qt's public include paths.
    if (name.filename() == "Qt6BuildInternals" || name.extension() == ".pri") {
        return true;
    }
    if (tree == "host") {
        return name.filename() == "pkgconfig" || name.filename().string().ends_with("-config");
    }
    return name == "bin" || name == "sbin" || name == "etc" || name == "usr/bin" ||
           name == "usr/sbin" || name == "usr/lib/cmake/Qt6/qt.toolchain.cmake";
}

void copyTree(const fs::path& from, const fs::path& to) {
    if (!fs::is_directory(fs::symlink_status(from)) || !fs::create_directory(to)) {
        throw std::runtime_error("Invalid SDK tree: " + from.string());
    }
    // The destination is new. Walk parents first, never descend into links, and never
    // merge a second tree into a prefix where a previous entry could redirect a write.
    const auto tree = to.filename();
    for (auto it = fs::recursive_directory_iterator(from); it != fs::recursive_directory_iterator{};
         ++it) {
        const auto name = it->path().lexically_relative(from);
        if (omit(tree, name)) {
            it.disable_recursion_pending();
            continue;
        }
        const auto dest = to / name;
        const auto status = it->symlink_status();
        if (fs::is_directory(status)) {
            fs::create_directory(dest);
        } else if (fs::is_symlink(status)) {
            fs::create_symlink(relativeLink(name, fs::read_symlink(it->path())), dest);
        } else if (!fs::is_regular_file(status)) {
            throw std::runtime_error("Unsupported SDK entry: " + name.string());
        } else if (tree == "staging" && name == "usr/lib/cmake/Qt6/Qt6Dependencies.cmake") {
            writeFile(dest, qtDependencies(it->path()));
        } else {
            fs::copy_file(it->path(), dest);
        }
    }
}

// Values are substituted into both Bash and CMake. Accept only literal compiler arguments.
string literal(const string& value) {
    if (value.empty() ||
        value.find_first_not_of(
            "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_./+-=,:") !=
            string::npos) {
        throw std::invalid_argument("Unsupported SDK toolchain argument: " + value);
    }
    return value;
}

string cmakeFile(const Toolchain& tool, const string& flags) {
    return "set(CMAKE_SYSTEM_NAME Linux)\nset(CMAKE_SYSTEM_PROCESSOR " +
           literal(tool.architecture) +
           ")\nget_filename_component(_sdk \"${CMAKE_CURRENT_LIST_DIR}/..\" ABSOLUTE)\n"
           "set(_cross \"${_sdk}/toolchain/" +
           literal(tool.cross_prefix) +
           "\")\n"
           "set(CMAKE_SYSROOT \"${_sdk}/toolchain/" +
           literal(tool.sysroot) +
           "\")\n"
           "set(_cpu \"" +
           flags + "\")\n" + R"cmake(set(_stage "${_sdk}/staging")
set(CMAKE_C_COMPILER "${_cross}gcc")
set(CMAKE_CXX_COMPILER "${_cross}g++")
set(CMAKE_C_FLAGS_INIT "${_cpu} -isystem \"${_stage}/usr/include\"")
set(CMAKE_CXX_FLAGS_INIT "${CMAKE_C_FLAGS_INIT}")
set(CMAKE_SKIP_RPATH ON CACHE BOOL "Do not embed SDK paths in target binaries")
foreach(_type EXE SHARED MODULE)
    set(CMAKE_${_type}_LINKER_FLAGS_INIT "-L\"${_stage}/usr/lib\" -L\"${_stage}/lib\" -Wl,-rpath-link,\"${_stage}/usr/lib:${_stage}/lib\"")
endforeach()
set(CMAKE_FIND_ROOT_PATH "${_stage}" "${CMAKE_SYSROOT}")
set(CMAKE_FIND_ROOT_PATH_MODE_PROGRAM NEVER)
set(CMAKE_FIND_ROOT_PATH_MODE_LIBRARY ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_INCLUDE ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_PACKAGE ONLY)
set(ENV{PKG_CONFIG_PATH} "")
set(ENV{PKG_CONFIG_SYSROOT_DIR} "${_stage}")
set(ENV{PKG_CONFIG_LIBDIR} "${_stage}/usr/lib/pkgconfig:${_stage}/usr/share/pkgconfig:${_stage}/lib/pkgconfig")
if(EXISTS "${_stage}/usr/lib/cmake/Qt6/Qt6Config.cmake")
    set(Qt6_DIR "${_stage}/usr/lib/cmake/Qt6" CACHE PATH "Target Qt")
    set(QT_HOST_PATH "${_sdk}/host" CACHE PATH "Qt build tools")
    set(QT_HOST_PATH_CMAKE_DIR "${_sdk}/host/lib/cmake" CACHE PATH "Qt build tool packages")
endif()
)cmake";
}

string environment(const Toolchain& tool, const string& flags) {
    return R"bash(# Source this file in Bash before building with Make or pkg-config.
LIGHTROOT_SDK="$(CDPATH= cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd -P)" || return 1
export LIGHTROOT_SDK
export LIGHTROOT_STAGING="$LIGHTROOT_SDK/staging"
export CMAKE_TOOLCHAIN_FILE="$LIGHTROOT_SDK/cmake/lightroot-toolchain.cmake"
)bash" + string("export LIGHTROOT_ARCH=") +
           literal(tool.architecture) +
           "\n"
           "export LIGHTROOT_SYSROOT=\"$LIGHTROOT_SDK/toolchain/" +
           literal(tool.sysroot) +
           "\"\n"
           "export CROSS_COMPILE=\"$LIGHTROOT_SDK/toolchain/" +
           literal(tool.cross_prefix) +
           "\"\n"
           "export CFLAGS=\"" +
           flags + "\"\n" + R"bash(export CXXFLAGS="$CFLAGS"
export PATH="${CROSS_COMPILE%/*}:$LIGHTROOT_SDK/host/bin:$PATH"
export CC="${CROSS_COMPILE}gcc" CXX="${CROSS_COMPILE}g++" CPP="${CROSS_COMPILE}cpp"
export AR="${CROSS_COMPILE}ar" AS="${CROSS_COMPILE}as" LD="${CROSS_COMPILE}ld"
export NM="${CROSS_COMPILE}nm" RANLIB="${CROSS_COMPILE}ranlib" STRIP="${CROSS_COMPILE}strip"
export OBJCOPY="${CROSS_COMPILE}objcopy" OBJDUMP="${CROSS_COMPILE}objdump"
export CPPFLAGS="--sysroot=$LIGHTROOT_SYSROOT -I$LIGHTROOT_STAGING/usr/include"
export LDFLAGS="--sysroot=$LIGHTROOT_SYSROOT -L$LIGHTROOT_STAGING/usr/lib -L$LIGHTROOT_STAGING/lib -Wl,-rpath-link,$LIGHTROOT_STAGING/usr/lib:$LIGHTROOT_STAGING/lib"
unset PKG_CONFIG_PATH
export PKG_CONFIG_SYSROOT_DIR="$LIGHTROOT_STAGING"
export PKG_CONFIG_LIBDIR="$LIGHTROOT_STAGING/usr/lib/pkgconfig:$LIGHTROOT_STAGING/usr/share/pkgconfig:$LIGHTROOT_STAGING/lib/pkgconfig"
)bash";
}

json manifest(const Toolchain& tool, const json& record) {
    auto compiler = record.at("toolchain");
    compiler.erase("recipe");
    compiler.erase("runtime_cache_hit");
    compiler["cross_prefix"] = "toolchain/" + tool.cross_prefix;
    compiler["sysroot"] = "toolchain/" + tool.sysroot;
    compiler["cflags"] = tool.cflags;
    auto packages = record.at("packages");
    for (auto& pkg : packages) {
        pkg.erase("recipe");
        // How we obtained a package belongs in build.json, not in the portable kit.
        pkg.erase("cache_hit");
        if (pkg.contains("patches")) {
            for (auto& patch : pkg.at("patches")) {
                patch.erase("path");
            }
        }
    }
    return {{"architecture", tool.architecture}, {"toolchain", compiler}, {"packages", packages}};
}
} // namespace

void exportSdk(const NativeProfile& profile, const fs::path& work, const fs::path& output,
               std::string_view record) {
    const auto& tool = profile.toolchain.value();
    const json record_json = json::parse(std::string(record));
    const auto sdk = output / "sdk";
    if (!fs::is_directory(fs::symlink_status(output)) || !fs::create_directory(sdk)) {
        throw std::runtime_error("Cannot create fresh SDK directory: " + sdk.string());
    }
    string flags;
    for (const auto& flag : tool.cflags) {
        flags += (flags.empty() ? "" : " ") + literal(flag);
    }
    fs::create_directory(sdk / "cmake");
    writeFile(sdk / "cmake/lightroot-toolchain.cmake", cmakeFile(tool, flags));
    writeFile(sdk / "environment-setup", environment(tool, flags));
    writeFile(sdk / "sdk.json", manifest(tool, record_json).dump(2) + "\n");
    copyTree(work / "sdk" / tool.source.directory, sdk / "toolchain");
    copyTree(work / "host", sdk / "host");
    copyTree(work / "staging", sdk / "staging");
    if (profile.sdk_archive) {
        if (fs::exists(fs::symlink_status(output / "sdk.tar.gz"))) {
            throw std::runtime_error("Refusing to replace sdk.tar.gz");
        }
        Command({"tar", "--sort=name", "--mtime=@0", "--owner=0", "--group=0", "--numeric-owner",
                 "-czf", "sdk.tar.gz", "sdk"},
                {{"PATH", "/usr/bin:/bin"}, {"LC_ALL", "C"}}, {.directory = output, .clean = true})
            .run();
    }
}
} // namespace lightroot
