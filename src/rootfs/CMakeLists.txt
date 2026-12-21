lightroot_library(lightroot_assembler rootfs::assembler assembly.cpp archive.cpp import.cpp)
target_link_libraries(lightroot_assembler PRIVATE LibArchive::LibArchive)

lightroot_library(lightroot_validator rootfs::validator validate.cpp)
target_link_libraries(lightroot_validator
    PUBLIC nlohmann_json::nlohmann_json
    PRIVATE LibArchive::LibArchive PkgConfig::ELF)
