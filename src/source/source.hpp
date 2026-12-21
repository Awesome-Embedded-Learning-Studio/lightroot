#pragma once

#include "base/network/download_cache.hpp"

#include <filesystem>

namespace lightroot {

/**
 * @file source.hpp
 * @brief A pinned source archive and the helper that fetches and unpacks it.
 */

/**
 * @brief A pinned tar or file input, or an in-tree source directory copied before building.
 */
struct Source {
    Download download{};
    std::filesystem::path directory, filename, local;
};

/**
 * @brief Fetch pinned sources through the download cache and unpack them
 * into private work directories.
 */
class SourceFetcher {
public:
    /**
     * @brief Construct a fetcher that resolves downloads through the given cache.
     * @param[in] cache Path of the download cache directory.
     */
    explicit SourceFetcher(std::filesystem::path cache);

    /**
     * @brief Create a new private destination and return its absolute source directory.
     * @param[in] source The pinned source to fetch and unpack.
     * @param[in] destination Directory under which the private work directory is created.
     * @param[in] local Optional path of a local archive used on a cache miss.
     * @return The absolute path of the unpacked source directory.
     *
     * A local archive is read only on a cache miss and must match the pinned digest.
     */
    [[nodiscard]] std::filesystem::path unpack(const Source& source,
                                               const std::filesystem::path& destination,
                                               const std::filesystem::path& local = {}) const;

private:
    DownloadCache cache_;
};
} // namespace lightroot
