set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON CACHE BOOL "Export commands for clangd and clang-tidy")
option(LIGHTROOT_FETCH_DEPS "Fetch missing JSON, TOML and spdlog sources" ON)
set(LIGHTROOT_SAMPLES "${CMAKE_CURRENT_SOURCE_DIR}/experiments/python-bootstrap/out"
    CACHE PATH "Optional reference rootfs samples for offline regression tests")
