#include "base/checksum/sha256.hpp"

#include "base/fileio/file.hpp"

#include <array>
#include <fstream>
#include <memory>
#include <openssl/evp.h>
#include <stdexcept>

namespace lightroot {
namespace fs = std::filesystem;
namespace {
std::string hexDigest(const unsigned char* digest) {
    constexpr auto HEX = "0123456789abcdef";
    std::string result;
    result.reserve(64);
    for (unsigned i = 0; i < 32; ++i) {
        result += HEX[digest[i] >> 4U];
        result += HEX[digest[i] & 0xFU];
    }
    return result;
}
} // namespace

std::string sha256Bytes(std::string_view data) {
    unsigned char digest[32];
    if (EVP_Digest(data.data(), data.size(), digest, nullptr, EVP_sha256(), nullptr) != 1) {
        throw std::runtime_error("SHA256 computation failed");
    }
    return hexDigest(digest);
}

std::string sha256(const fs::path& path) {
    std::ifstream in(path, std::ios::binary);
    if (!in) {
        throw std::runtime_error("Cannot hash " + path.string());
    }
    const std::unique_ptr<EVP_MD_CTX, decltype(&EVP_MD_CTX_free)> ctx(EVP_MD_CTX_new(),
                                                                      EVP_MD_CTX_free);
    if (!ctx || EVP_DigestInit_ex(ctx.get(), EVP_sha256(), nullptr) != 1) {
        throw std::runtime_error("SHA256 initialization failed");
    }
    std::array<char, IO_BUFFER_SIZE> bytes{};
    do {
        in.read(bytes.data(), bytes.size());
        if (EVP_DigestUpdate(ctx.get(), bytes.data(), in.gcount()) != 1) {
            throw std::runtime_error("SHA256 update failed");
        }
    } while (in);
    unsigned char digest[32];
    if (!in.eof() || in.bad() || EVP_DigestFinal_ex(ctx.get(), digest, nullptr) != 1) {
        throw std::runtime_error("Failed to hash " + path.string());
    }
    return hexDigest(digest);
}
} // namespace lightroot
