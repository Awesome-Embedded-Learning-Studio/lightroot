#include "base/network/download_cache.hpp"

#include "base/checksum/sha256.hpp"
#include "base/logging/log.hpp"

#include <algorithm>
#include <atomic>
#include <cstddef>
#include <cstdio>
#include <curl/curl.h>
#include <exception>
#include <memory>
#include <mutex>
#include <stdexcept>
#include <string>
#include <thread>
#include <unistd.h>
#include <utility>

namespace lightroot {
namespace fs = std::filesystem;
namespace {
class Transfer {
    std::unique_ptr<CURL, decltype(&curl_easy_cleanup)> curl_{curl_easy_init(), curl_easy_cleanup};

    void set(CURLoption key, auto value) {
        auto const rc = curl_easy_setopt(curl_.get(), key, value);
        if (rc != CURLE_OK) {
            throw std::runtime_error(curl_easy_strerror(rc));
        }
    }

public:
    Transfer() {
        if (!curl_) {
            throw std::runtime_error("Cannot initialize libcurl");
        }
        set(CURLOPT_PROTOCOLS_STR, "https");
        set(CURLOPT_REDIR_PROTOCOLS_STR, "https");
        set(CURLOPT_FOLLOWLOCATION, 1L);
        set(CURLOPT_MAXREDIRS, 5L);
        set(CURLOPT_FAILONERROR, 1L);
        set(CURLOPT_NOSIGNAL, 1L);
        set(CURLOPT_TIMEOUT, 120L);
    }

    void download(const Download& file, const fs::path& dest, const fs::path& tmp) {
        set(CURLOPT_URL, file.url.c_str());
        set(CURLOPT_MAXFILESIZE_LARGE, static_cast<curl_off_t>(file.bytes));
        for (int attempt = 1; attempt <= 3; ++attempt) {
            std::unique_ptr<FILE, int (*)(FILE*)> stream(fopen(tmp.c_str(), "wb"), fclose);
            if (!stream) {
                throw std::runtime_error("Cannot create " + tmp.string());
            }
            set(CURLOPT_WRITEDATA, stream.get());
            auto const rc = curl_easy_perform(curl_.get());
            if (fclose(stream.release()) != 0) {
                throw std::runtime_error("Cache write failed");
            }
            if (rc == CURLE_OK) {
                break;
            }
            if (attempt == 3) {
                throw std::runtime_error(file.url + ": " + curl_easy_strerror(rc));
            }
        }
        if (fs::file_size(tmp) != file.bytes || sha256(tmp) != file.digest) {
            throw std::runtime_error("Download checksum mismatch: " + file.url);
        }
        fs::rename(tmp, dest);
    }
};

class DownloadBatch {
    const DownloadCache& cache_;
    const std::vector<Download>& files_;
    fs::path temp_;
    std::atomic_size_t next_, fetched_;
    std::exception_ptr failure_;
    std::mutex lock_;

    void work() {
        try {
            Transfer transfer;
            for (;;) {
                auto const index = next_.fetch_add(1);
                if (index >= files_.size()) {
                    break;
                }
                const auto& item = files_[index];
                if (cache_.hit(item)) {
                    continue;
                }
                transfer.download(item, cache_.fileFor(item), temp_ / std::to_string(index));
                ++fetched_;
            }
        } catch (...) {
            next_.store(files_.size());
            std::scoped_lock const guard(lock_);
            if (!failure_) {
                failure_ = std::current_exception();
            }
        }
    }

public:
    DownloadBatch(const DownloadCache& cache, const std::vector<Download>& files)
        : cache_(cache), files_(files) {
        fs::create_directories(cache_.path());
        auto pattern = (cache_.path() / ".download-XXXXXX").string();
        if (mkdtemp(pattern.data()) == nullptr) {
            throw std::runtime_error("Cannot create cache workspace");
        }
        temp_ = pattern;
    }

    ~DownloadBatch() {
        std::error_code ec;
        fs::remove_all(temp_, ec);
    }

    void run() {
        if (curl_global_init(CURL_GLOBAL_DEFAULT) != CURLE_OK) {
            throw std::runtime_error("libcurl init failed");
        }
        struct Cleanup {
            ~Cleanup() { curl_global_cleanup(); }
        } const cleanup;
        std::vector<std::jthread> pool;
        for (size_t i = 0; i < std::min<size_t>(6, files_.size()); ++i) {
            pool.emplace_back(&DownloadBatch::work, this);
        }
        for (auto& thread : pool) {
            thread.join();
        }
        if (failure_) {
            std::rethrow_exception(failure_);
        }
        log("download", std::to_string(files_.size()) + " verified, " +
                            std::to_string(fetched_.load()) + " downloaded");
    }
};
} // namespace

DownloadCache::DownloadCache(fs::path cache) : cache_(std::move(cache)) {}

bool DownloadCache::hit(const Download& file) const {
    auto const path = fileFor(file); // validates the digest as a side effect
    return fs::is_regular_file(fs::symlink_status(path)) && fs::file_size(path) == file.bytes &&
           sha256(path) == file.digest;
}

fs::path DownloadCache::fileFor(const Download& file) const {
    if (file.digest.size() != 64 ||
        file.digest.find_first_not_of("0123456789abcdef") != std::string::npos) {
        throw std::runtime_error("Invalid cache digest");
    }
    return cache_ / file.digest;
}

void DownloadCache::fetch(const std::vector<Download>& files) const {
    DownloadBatch(*this, files).run();
}
} // namespace lightroot
