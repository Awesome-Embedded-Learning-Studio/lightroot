# Download only the upstream amalgamated headers, never run third-party build scripts.
function(lightroot_header name target directory header url digest)
    if(TARGET ${target})
        return()
    endif()

    set(include_dir "${PROJECT_BINARY_DIR}/_deps/${name}-include")
    get_filename_component(filename "${url}" NAME)
    if(${directory})
        # A local install may consist of several headers with relative includes.
        if(EXISTS "${${directory}}/${header}")
            set(include_dir "${${directory}}")
        elseif(EXISTS "${${directory}}/${filename}")
            # Put a standalone header under its expected include path.
            configure_file("${${directory}}/${filename}" "${include_dir}/${header}" COPYONLY)
        else()
            message(FATAL_ERROR "No ${filename} or ${header} found in ${${directory}}")
        endif()
    else()
        if(LIGHTROOT_FETCH_DEPS)
            FetchContent_Declare(${name} URL "${url}" URL_HASH SHA256=${digest}
                DOWNLOAD_NO_EXTRACT TRUE TLS_VERIFY ON TIMEOUT 90)
            FetchContent_MakeAvailable(${name})
            configure_file("${${name}_SOURCE_DIR}/${filename}" "${include_dir}/${header}" COPYONLY)
        elseif(NOT EXISTS "${include_dir}/${header}")
            message(FATAL_ERROR
                "Install ${target}, set -D${directory}=<include directory> or enable LIGHTROOT_FETCH_DEPS")
        endif()
        file(SHA256 "${include_dir}/${header}" actual)
        if(NOT actual STREQUAL digest)
            message(FATAL_ERROR "Checksum mismatch in cached ${header}")
        endif()
    endif()

    add_library(${target} INTERFACE IMPORTED)
    target_include_directories(${target} INTERFACE "${include_dir}")
endfunction()
