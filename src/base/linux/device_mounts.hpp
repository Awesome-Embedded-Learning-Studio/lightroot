#pragma once

#include <filesystem>
#include <vector>

namespace lightroot {

/**
 * @file device_mounts.hpp
 * @brief Scoped tracker for the device nodes mounted into a worker root.
 */

/**
 * @brief Owns the mount records of a worker root and unmounts them on
 * destruction, so a destroyed object never leaves mounts behind.
 */
class DeviceMounts {
public:
    /**
     * @brief Starts with the worker root under which mounts are recorded.
     *
     * @param [in] root Worker root the tracked mounts live under.
     */
    explicit DeviceMounts(const std::filesystem::path& root);
    DeviceMounts(const DeviceMounts&) = delete;
    DeviceMounts& operator=(const DeviceMounts&) = delete;

    /**
     * @brief Unmounts everything still mounted.
     */
    ~DeviceMounts();

    /**
     * @brief Detaches every recorded mount and empties the record.
     */
    void unmount();

private:
    /**
     * @brief Detaches every mount recorded so far, quietly, leaving the
     * list empty.
     */
    void detachAll() noexcept;

    std::vector<std::filesystem::path> mounted_;
};

} // namespace lightroot
