#pragma once

#include "builder/native/package_builder.hpp"

#include <functional>

namespace lightroot {

/**
 * @file cache.hpp
 * @brief Local, content-addressed package installations, separate from source downloads.
 */

/**
 * @brief Restore or build one private installation while holding only that package's lock.
 * Dependency keys must already be available. A hit never runs source or install commands.
 */
class PackageCache {
public:
    PackageCache(const NativeProfile& profile, const std::string& architecture);

    [[nodiscard]] PackageResult runtime(const std::filesystem::path& layer,
                                        const std::function<void()>& build) const;

    [[nodiscard]] PackageResult obtain(const Package& package, const BuildResults& dependencies,
                                       const std::filesystem::path& layer,
                                       const std::filesystem::path& staging,
                                       const std::function<void()>& build) const;

private:
    std::filesystem::path directory_;
    std::string environment_;
    unsigned jobs_;
};
} // namespace lightroot
