#pragma once

#include <filesystem>
#include <string_view>

namespace lightroot {

/**
 * @file temporary_directory.hpp
 * @brief A private directory under a parent, removed when the handle dies.
 */

/**
 * @brief A directory tree that the handle owns.
 *
 * Either mkdtemp(3) creates the directory under a parent, or the handle adopts
 * a directory that already exists. In both cases the handle removes the whole
 * tree when it dies. Copying is disabled so two owners can never remove the
 * same tree, and moving hands the directory to the destination handle.
 */
class TemporaryDirectory {
public:
    /**
     * @brief Takes ownership of an existing directory.
     * @param [in] path The directory to remove when the handle dies.
     */
    explicit TemporaryDirectory(const std::filesystem::path& path) noexcept;

    /**
     * @brief Creates the directory as parent / prefix-XXXXXX.
     *
     * The parent must already exist.
     *
     * @param [in] parent The directory to create the private directory under.
     * @param [in] prefix The start of the directory name.
     * @param [in] context The action named in an error message, empty to name
     * the pattern alone.
     * @throws std::system_error carrying errno when mkdtemp(3) fails.
     */
    TemporaryDirectory(const std::filesystem::path& parent, std::string_view prefix,
                       std::string_view context = {});

    /**
     * @brief Removes the directory tree when the handle still owns one.
     */
    ~TemporaryDirectory();

    TemporaryDirectory(const TemporaryDirectory&) = delete;
    TemporaryDirectory& operator=(const TemporaryDirectory&) = delete;

    /**
     * @brief Takes the directory from another handle, which is left empty.
     * @param [in] other The handle to take the directory from.
     */
    TemporaryDirectory(TemporaryDirectory&& other) noexcept;

    /**
     * @brief Takes the directory from another handle and removes the held one.
     * @param [in] other The handle to take the directory from.
     * @return This handle.
     */
    TemporaryDirectory& operator=(TemporaryDirectory&& other) noexcept;

    /**
     * @brief Returns the directory path.
     * @return The directory path, empty after a move or a release.
     */
    [[nodiscard]] const std::filesystem::path& path() const noexcept { return path_; }

    /**
     * @brief Gives up the directory without removing it.
     * @return The directory path.
     */
    std::filesystem::path release() noexcept;

private:
    std::filesystem::path path_;
};

} // namespace lightroot
