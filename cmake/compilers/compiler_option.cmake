if(NOT CMAKE_SYSTEM_NAME STREQUAL "Linux")
    message(FATAL_ERROR "The distribution bootstrap prototype requires Linux user namespaces")
endif()

add_library(lightroot_compiler_options INTERFACE)
if(CMAKE_CXX_COMPILER_ID MATCHES "^(GNU|Clang)$")
    include("${CMAKE_CURRENT_LIST_DIR}/target/gnu_style.cmake")
endif()

# Public headers need the language standard and include root, not our warnings.
function(lightroot_library name alias)
    add_library(${name} STATIC ${ARGN})
    add_library(lightroot::${alias} ALIAS ${name})
    target_compile_features(${name} PUBLIC cxx_std_23)
    target_include_directories(${name} PUBLIC "${PROJECT_SOURCE_DIR}/src")
    target_link_libraries(${name} PRIVATE lightroot_compiler_options)
endfunction()
