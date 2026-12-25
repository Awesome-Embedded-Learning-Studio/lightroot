#include "rootfs/elf.hpp"

#include <fstream>
#include <string_view>

namespace lightroot::rootfs {

bool hasElfMagic(const std::filesystem::path& path) {
    std::ifstream in(path, std::ios::binary);
    char magic[4];
    return in.read(magic, sizeof magic) && std::string_view(magic, 4) == "\177ELF";
}

} // namespace lightroot::rootfs
