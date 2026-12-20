#include "base/fileio/file.hpp"

#include <fstream>
#include <iterator>
#include <stdexcept>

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

std::string readFile(const fs::path& path) {
    std::ifstream in(path, std::ios::binary);
    if (!in) {
        throw std::runtime_error("Cannot open " + path.string());
    }
    return {std::istreambuf_iterator<char>(in), {}};
}
} // namespace lightroot
