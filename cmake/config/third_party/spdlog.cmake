# spdlog is used header-only with its bundled fmt. We fetch the release tarball
# with CPM but never run its CMakeLists, so it cannot pull in a system fmt or
# change our build flags. The INTERFACE target only exposes the include tree.
set(CPM_DOWNLOAD spdlog)
set(CPM_DOWNLOAD_VERSION 1.17.0)
if(NOT TARGET lr_spdlog)
    if(LIGHTROOT_FETCH_DEPS)
        CPMAddPackage(NAME spdlog VERSION ${CPM_DOWNLOAD_VERSION}
            URL https://github.com/gabime/spdlog/archive/refs/tags/v${CPM_DOWNLOAD_VERSION}.tar.gz
            URL_HASH SHA256=d8862955c6d74e5846b3f580b1605d2428b11d97a410d86e2fb13e857cd3a744
            DOWNLOAD_EXTRACT_TIMESTAMP ON
            SYSTEM YES
            EXCLUDE_FROM_ALL YES)
        set(SPDLOG_INCLUDE_DIR "${spdlog_SOURCE_DIR}/include" CACHE INTERNAL "")
    elseif(NOT SPDLOG_INCLUDE_DIR)
        message(FATAL_ERROR
            "spdlog headers missing; configure with LIGHTROOT_FETCH_DEPS=ON or point SPDLOG_INCLUDE_DIR at an spdlog include tree")
    endif()

    add_library(lr_spdlog INTERFACE IMPORTED)
    target_include_directories(lr_spdlog INTERFACE "${SPDLOG_INCLUDE_DIR}")
    # Header-only mode. Leave SPDLOG_FMT_EXTERNAL undefined so fmt/fmt.h resolves
    # to the bundled copy under include/spdlog/fmt/bundled; "=0" would count as defined.
    target_compile_definitions(lr_spdlog INTERFACE SPDLOG_HEADER_ONLY)
endif()
