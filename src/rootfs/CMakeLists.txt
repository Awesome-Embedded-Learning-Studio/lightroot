lightroot_library(lightroot_assembler rootfs::assembler assembly.cpp archive.cpp import.cpp)
target_link_libraries(lightroot_assembler PRIVATE LibArchive::LibArchive lightroot::base::fileio)

lightroot_library(lightroot_elf rootfs::elf elf.cpp)

lightroot_library(lightroot_validator rootfs::validator validate.cpp debian_target.cpp
    report.cpp)
target_link_libraries(lightroot_validator
    PRIVATE lightroot::rootfs::elf nlohmann_json::nlohmann_json
    PRIVATE LibArchive::LibArchive PkgConfig::ELF)
