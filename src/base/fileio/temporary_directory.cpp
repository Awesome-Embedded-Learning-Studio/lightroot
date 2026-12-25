#include "base/fileio/temporary_directory.hpp"

#include <cerrno>
#include <cstdlib>
#include <string>
#include <system_error>
#include <utility>

namespace lightroot {
namespace {

void discard(const std::filesystem::path& path) noexcept {
    if (!path.empty()) {
        std::error_code ec;
        std::filesystem::remove_all(path, ec);
    }
}

} // namespace

TemporaryDirectory::TemporaryDirectory(const std::filesystem::path& path) noexcept : path_(path) {}

TemporaryDirectory::TemporaryDirectory(const std::filesystem::path& parent, std::string_view prefix,
                                       std::string_view context) {
    std::string pattern = (parent / (std::string(prefix) + "-XXXXXX")).string();
    if (mkdtemp(pattern.data()) == nullptr) {
        throw std::system_error(errno, std::generic_category(),
                                context.empty() ? pattern : std::string(context) + ": " + pattern);
    }
    path_ = std::move(pattern);
}

TemporaryDirectory::~TemporaryDirectory() {
    discard(path_);
}

TemporaryDirectory::TemporaryDirectory(TemporaryDirectory&& other) noexcept
    : path_(other.release()) {}

TemporaryDirectory& TemporaryDirectory::operator=(TemporaryDirectory&& other) noexcept {
    if (this != &other) {
        discard(path_);
        path_ = other.release();
    }
    return *this;
}

std::filesystem::path TemporaryDirectory::release() noexcept {
    std::filesystem::path path = std::move(path_);
    path_.clear();
    return path;
}

} // namespace lightroot
