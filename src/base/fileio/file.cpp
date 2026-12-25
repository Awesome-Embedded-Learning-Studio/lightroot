#include "base/fileio/file.hpp"

#include "base/fileio/descriptor.hpp"

#include <cerrno>
#include <fcntl.h>
#include <fstream>
#include <iterator>
#include <stdexcept>
#include <unistd.h>

namespace lightroot {
namespace fs = std::filesystem;

void writeFile(const fs::path& path, std::string_view data) {
    std::ofstream out(path, std::ios::binary);
    out << data;
    out.close();
    if (!out) {
        throw std::runtime_error("Cannot write " + path.string());
    }
}

void writeFileNew(const fs::path& path, std::string_view data) {
    FileDescriptor out = FileDescriptor::open(path, O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0666);
    std::size_t written = 0;
    while (written < data.size()) {
        const auto n = ::write(out.get(), data.data() + written, data.size() - written);
        if (n < 0 && errno == EINTR) {
            continue;
        }
        if (n <= 0) {
            throw std::runtime_error("Cannot write " + path.string());
        }
        written += static_cast<std::size_t>(n);
    }
}

std::string readFile(const fs::path& path) {
    std::ifstream in(path, std::ios::binary);
    if (!in) {
        throw std::runtime_error("Cannot open " + path.string());
    }
    return {std::istreambuf_iterator<char>(in), {}};
}
} // namespace lightroot
