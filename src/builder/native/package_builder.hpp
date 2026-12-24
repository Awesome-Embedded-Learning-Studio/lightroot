#pragma once

#include "builder/native/toolchain.hpp"

namespace lightroot {

/**
 * @file package_builder.hpp
 * @brief The configure/build/install driver for one package and the
 * dependency-ordered SDK layer append.
 */

/**
 * @brief Private directories, compiler and execution settings shared by one
 * build: the work and layers directories, the compiler paths, the target
 * architecture and the job count.
 */
struct BuildContext {
    std::filesystem::path work, layers, host, staging, dependencies;
    CompilerPaths compiler;
    Args cflags;
    std::string architecture;
    unsigned jobs;
};

/**
 * @brief Builds one package through its configure, build and install
 * commands inside the shared build context.
 */
class PackageBuilder {
public:
    /**
     * @brief Binds the builder to a build context and a source fetcher.
     * @return The constructed builder.
     */
    PackageBuilder(const BuildContext& context, const SourceFetcher& fetcher)
        : context_(context), fetcher_(fetcher) {}

    /**
     * @brief Configures, builds and installs one package, staging the result
     * as a layer.
     * @param [in] package The package description from the native profile.
     * @return The path of the staged layer directory.
     */
    [[nodiscard]] std::filesystem::path build(const Package& package) const;

private:
    const BuildContext& context_;
    const SourceFetcher& fetcher_;
};

/// Cache provenance indexed by the package instance name.
struct PackageResult {
    std::string key;
    bool hit = false;
};

struct BuildResults {
    std::map<std::string, PackageResult> packages;
    PackageResult runtime;
};

/**
 * @brief Appends SDK and package layers in dependency order, leaving the
 * static layers untouched.
 * @param [in] profile The parsed native profile.
 * @param [in] architecture The target architecture.
 * @param [in] work The private work directory of this build.
 * @param [in,out] layers The layer list to extend.
 * @return Package cache decisions, empty when caching is disabled.
 */
[[nodiscard]] BuildResults buildNative(const NativeProfile& profile,
                                       const std::string& architecture,
                                       const std::filesystem::path& work,
                                       std::vector<std::filesystem::path>& layers);

} // namespace lightroot
