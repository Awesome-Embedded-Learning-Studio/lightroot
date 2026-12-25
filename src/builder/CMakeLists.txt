set(profile_fields_file "${PROJECT_SOURCE_DIR}/tools/validate/src/lightroot_validate/fields.toml")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${profile_fields_file}")
file(READ "${profile_fields_file}" LIGHTROOT_PROFILE_FIELDS)
configure_file(profile_fields.hpp.in profile_fields.hpp @ONLY)

lightroot_library(lightroot_profile profile profile.cpp assembly_profile.cpp native/recipe.cpp)
target_include_directories(lightroot_profile PRIVATE "${CMAKE_CURRENT_BINARY_DIR}")
target_link_libraries(lightroot_profile PRIVATE tomlplusplus::tomlplusplus
    lightroot::rootfs::validator)

lightroot_library(lightroot_native builder::native native/package_builder.cpp native/toolchain.cpp
    native/install.cpp native/cache.cpp native/sdk.cpp)
target_link_libraries(lightroot_native PRIVATE lightroot::source lightroot::base::process lightroot::base::logging
    lightroot::base::checksum lightroot::base::fileio lightroot::base::linux lightroot::rootfs::elf
    nlohmann_json::nlohmann_json)

lightroot_library(lightroot_assembly builder::assembly assembly.cpp)
target_link_libraries(lightroot_assembly PRIVATE lightroot::rootfs::assembler
    lightroot::rootfs::validator lightroot::base::checksum lightroot::base::fileio
    lightroot::image::ext2 lightroot::base::logging lightroot::builder::native lightroot::base::process
    lightroot::base::linux nlohmann_json::nlohmann_json)

add_subdirectory(distribution)

lightroot_library(lightroot_core builder build.cpp)
target_link_libraries(lightroot_core
    PUBLIC lightroot::profile
    PRIVATE lightroot::distribution::apt lightroot::rootfs::validator
    lightroot::base::fileio lightroot::base::checksum lightroot::base::logging
    lightroot::base::process lightroot::base::network lightroot::base::linux
    nlohmann_json::nlohmann_json)
