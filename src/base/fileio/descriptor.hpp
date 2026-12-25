#pragma once

#include <filesystem>
#include <sys/types.h>

namespace lightroot {

/**
 * @file descriptor.hpp
 * @brief Owning handle for a POSIX file descriptor.
 */

/**
 * @brief A file descriptor with exactly one owner.
 *
 * The handle closes the descriptor when it dies. Copying is disabled so two
 * owners can never close the same descriptor, and moving hands the descriptor
 * to the destination handle.
 */
class FileDescriptor {
public:
    /**
     * @brief Creates an empty handle that owns no descriptor.
     */
    FileDescriptor() noexcept = default;

    /**
     * @brief Takes ownership of an already open descriptor.
     * @param [in] fd The descriptor to close later, or -1 for none.
     */
    explicit FileDescriptor(int fd) noexcept;

    /**
     * @brief Opens a file and reports a failure as an exception.
     *
     * The flags reach open(2) unchanged, so the caller decides whether the
     * descriptor survives exec.
     *
     * @param [in] path The file to open.
     * @param [in] flags The open(2) flags.
     * @param [in] mode The permissions of a newly created file.
     * @return The handle for the open descriptor.
     * @throws std::system_error carrying errno when open(2) fails.
     */
    static FileDescriptor open(const std::filesystem::path& path, int flags, mode_t mode = 0600);

    /**
     * @brief Closes the descriptor when the handle owns one.
     */
    ~FileDescriptor();

    FileDescriptor(const FileDescriptor&) = delete;
    FileDescriptor& operator=(const FileDescriptor&) = delete;

    /**
     * @brief Takes the descriptor from another handle, which is left empty.
     * @param [in] other The handle to take the descriptor from.
     */
    FileDescriptor(FileDescriptor&& other) noexcept;

    /**
     * @brief Takes the descriptor from another handle and closes the held one.
     * @param [in] other The handle to take the descriptor from.
     * @return This handle.
     */
    FileDescriptor& operator=(FileDescriptor&& other) noexcept;

    /**
     * @brief Returns the held descriptor.
     * @return The descriptor, or -1 when the handle is empty.
     */
    [[nodiscard]] int get() const noexcept { return fd_; }

    /**
     * @brief Gives up the descriptor without closing it.
     * @return The descriptor, or -1 when the handle is empty.
     */
    int release() noexcept;

private:
    int fd_ = -1;
};

} // namespace lightroot
