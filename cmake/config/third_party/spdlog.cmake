# spdlog is used header-only with its bundled fmt. We fetch the release tarball
# with CPM in DOWNLOAD_ONLY mode, so its CMakeLists never runs: it cannot pull
# in a system fmt or change our build flags. The INTERFACE target only exposes
# the include tree.
if(NOT TARGET lr_spdlog)
    if(SPDLOG_INCLUDE_DIR)
        set(spdlog_include "${SPDLOG_INCLUDE_DIR}")
    elseif(LIGHTROOT_FETCH_DEPS AND NOT FETCHCONTENT_FULLY_DISCONNECTED)
        # CMP0135 (CMake 3.24+) uses extraction time instead of archive timestamps.
        if(POLICY CMP0135)
            cmake_policy(SET CMP0135 NEW)
        endif()
        CPMAddPackage(NAME spdlog VERSION 1.17.0
            URL https://github.com/gabime/spdlog/archive/refs/tags/v1.17.0.tar.gz
            URL_HASH SHA256=d8862955c6d74e5846b3f580b1605d2428b11d97a410d86e2fb13e857cd3a744
            TLS_VERIFY ON
            DOWNLOAD_ONLY YES)
        set(lr_spdlog_cached_include "${spdlog_SOURCE_DIR}/include" CACHE INTERNAL "")
        set(spdlog_include "${lr_spdlog_cached_include}")
    else()
        set(spdlog_include "${lr_spdlog_cached_include}")
    endif()
    foreach(header IN ITEMS spdlog.h sinks/stdout_color_sinks.h fmt/bundled/format.h)
        if(NOT spdlog_include OR NOT EXISTS "${spdlog_include}/spdlog/${header}")
            message(FATAL_ERROR
                "Missing spdlog/${header}. Set -DSPDLOG_INCLUDE_DIR=<include-directory> with bundled fmt or enable LIGHTROOT_FETCH_DEPS")
        endif()
    endforeach()

    add_library(lr_spdlog INTERFACE IMPORTED)
    target_include_directories(lr_spdlog INTERFACE "${spdlog_include}")
    target_link_libraries(lr_spdlog INTERFACE Threads::Threads)
    # spdlog enables header-only mode and its bundled fmt by default.
endif()
