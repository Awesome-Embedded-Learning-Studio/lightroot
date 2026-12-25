#include "base/linux/rename.hpp"

#include <cerrno>
#include <fcntl.h>
#include <linux/fs.h>
#include <system_error>
#include <unistd.h>

namespace lightroot {
namespace {

void renameAt2(const std::filesystem::path& from, const std::filesystem::path& to,
               unsigned int flags) {
    if (renameat2(AT_FDCWD, from.c_str(), AT_FDCWD, to.c_str(), flags) != 0) {
        throw std::system_error(errno, std::generic_category(), to.string());
    }
}

} // namespace

void renameNoReplace(const std::filesystem::path& from, const std::filesystem::path& to) {
    renameAt2(from, to, RENAME_NOREPLACE);
}

void renameExchange(const std::filesystem::path& from, const std::filesystem::path& to) {
    renameAt2(from, to, RENAME_EXCHANGE);
}

} // namespace lightroot
