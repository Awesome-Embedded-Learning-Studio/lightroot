cmake_minimum_required(VERSION 3.22)
include("${CMAKE_CURRENT_LIST_DIR}/cmake/BuildConfig.cmake")
project(lightroot VERSION 0.1.0 LANGUAGES CXX)

include("${PROJECT_SOURCE_DIR}/cmake/compilers/compiler_option.cmake")
lightroot_find_third_parties()

add_subdirectory(src/base)
add_subdirectory(src/source)
add_subdirectory(src/image)
add_subdirectory(src/rootfs)
add_subdirectory(src/builder)
add_subdirectory(src/cli)

include(CTest)
if(BUILD_TESTING)
    add_subdirectory(tests)
endif()
