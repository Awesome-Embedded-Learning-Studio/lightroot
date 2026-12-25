lightroot_library(lightroot_fileio base::fileio fileio/file.cpp fileio/descriptor.cpp
    fileio/temporary_directory.cpp)

lightroot_library(lightroot_checksum base::checksum checksum/sha256.cpp)
target_link_libraries(lightroot_checksum PRIVATE OpenSSL::Crypto)

lightroot_library(lightroot_logging base::logging logging/log.cpp)
target_link_libraries(lightroot_logging PRIVATE lr_spdlog)

lightroot_library(lightroot_process base::process process/command.cpp process/hook.cpp)
target_link_libraries(lightroot_process PRIVATE lightroot::base::fileio)

lightroot_library(lightroot_network base::network network/download_cache.cpp)
target_link_libraries(lightroot_network
    PRIVATE lightroot::base::checksum lightroot::base::logging lightroot::base::fileio
    PkgConfig::CURL Threads::Threads)

lightroot_library(lightroot_linux base::linux linux/root_filesystem.cpp linux/device_mounts.cpp
    linux/mount_detail.cpp linux/rename.cpp)
target_link_libraries(lightroot_linux
    PRIVATE lightroot::base::fileio lightroot::base::process LibArchive::LibArchive)
