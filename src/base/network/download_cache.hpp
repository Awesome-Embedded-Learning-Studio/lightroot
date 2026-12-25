#pragma once
#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace lightroot {

/**
 * @file download_cache.hpp
 * @brief Content-addressed download cache with digest verification.
 */

/**
 * @brief One file to fetch, described by its URL, its size in bytes, and
 * its expected sha256 digest.
 */
struct Download {
    std::string url;
    std::uintmax_t bytes;
    std::string digest;
};

/**
 * @brief One download cache directory, held by value.
 *
 * Verification of a digest and a cache hit check live here. The batched
 * transfer lives in the .cpp.
 */
class DownloadCache {
public:
    /**
     * @brief Adopts cache as the directory backing this cache.
     *
     * @param [in] cache Directory the cached files are stored under.
     */
    explicit DownloadCache(std::filesystem::path cache);
    DownloadCache(const DownloadCache&) = delete;
    DownloadCache& operator=(const DownloadCache&) = delete;

    /**
     * @brief Returns the directory backing this cache.
     *
     * @return The cache directory the object was created with.
     */
    [[nodiscard]] const std::filesystem::path& path() const noexcept { return cache_; }

    /**
     * @brief Checks the stored file against the digest of @p file.
     *
     * No network access happens on this path.
     *
     * @param [in] file Download whose digest and size are checked.
     * @return True when the digest is well-formed and the stored file
     * matches it in size and sha256.
     */
    [[nodiscard]] bool hit(const Download& file) const;

    /**
     * @brief Verifies a staged copy against the size and the digest of @p file,
     * then moves it to its cache path.
     *
     * @param [in] file Download the copy must match.
     * @param [in] staged Path of the private copy to verify and move.
     * @param [in] subject What to name in the error message, empty to name the
     * URL or the staged path.
     * @throws std::runtime_error When the copy fails the check.
     */
    void publish(const Download& file, const std::filesystem::path& staged,
                 std::string_view subject = {}) const;

    /**
     * @brief Brings every file into the cache, in parallel, skipping hits.
     *
     * @param [in] files Downloads to make present in the cache.
     */
    void fetch(const std::vector<Download>& files) const;

    /**
     * @brief Returns where a file is stored inside the cache, keyed by its
     * digest.
     *
     * @param [in] file Download whose storage path is wanted.
     * @return The cache path for the file.
     * @throws std::runtime_error when the digest is not 64 hex characters.
     */
    [[nodiscard]] std::filesystem::path fileFor(const Download& file) const;

private:
    std::filesystem::path cache_;
};
} // namespace lightroot
