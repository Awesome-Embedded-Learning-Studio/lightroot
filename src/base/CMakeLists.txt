lightroot_library(lightroot_fileio base::fileio fileio/file.cpp)

lightroot_library(lightroot_checksum base::checksum checksum/sha256.cpp)
target_link_libraries(lightroot_checksum PRIVATE OpenSSL::Crypto)

lightroot_library(lightroot_logging base::logging logging/log.cpp)
target_link_libraries(lightroot_logging PRIVATE spdlog::spdlog)

lightroot_library(lightroot_process base::process process/command.cpp process/hook.cpp)

lightroot_library(lightroot_network base::network network/download_cache.cpp)
target_link_libraries(lightroot_network
    PRIVATE lightroot::base::checksum lightroot::base::logging
    PkgConfig::CURL Threads::Threads)

lightroot_library(lightroot_linux base::linux linux/root_filesystem.cpp linux/device_mounts.cpp)
target_link_libraries(lightroot_linux
    PRIVATE lightroot::base::fileio lightroot::base::process LibArchive::LibArchive)
