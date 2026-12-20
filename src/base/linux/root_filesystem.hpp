#pragma once

#include <filesystem>

namespace lightroot {

/**
 * @file root_filesystem.hpp
 * @brief Private per-worker root filesystem mounted over a directory.
 */

/**
 * @brief One private root for a worker process, held by value.
 *
 * mount() lays a tmpfs over the path inside the worker's private mount
 * namespace. pack() streams that root into an archive without copying it
 * anywhere.
 */
class RootFilesystem {
public:
    /**
     * @brief Adopts path as the directory covered by the private root.
     *
     * @param [in] path Directory the tmpfs is laid over on mount().
     */
    explicit RootFilesystem(std::filesystem::path path);
    RootFilesystem(const RootFilesystem&) = delete;
    RootFilesystem& operator=(const RootFilesystem&) = delete;

    /**
     * @brief Detaches the tmpfs quietly, whatever state the object is in.
     */
    ~RootFilesystem();

    /**
     * @brief Lays a tmpfs over the path inside the caller's mount namespace.
     *
     * @throws std::system_error when mounting fails.
     */
    void mount();

    /**
     * @brief Returns the directory the private root covers.
     *
     * @return The path the object was created with.
     */
    [[nodiscard]] const std::filesystem::path& path() const noexcept { return path_; }

    /**
     * @brief Streams the root's contents into an archive without copying
     * them anywhere first.
     *
     * @param [in] archive Destination archive file.
     * @throws std::system_error when packing fails.
     */
    void pack(const std::filesystem::path& archive) const;

private:
    /**
     * @brief Detaches the tmpfs quietly, whatever state the object is in.
     */
    void release() noexcept;

    std::filesystem::path path_;
    bool mounted_ = false;
};

} // namespace lightroot
