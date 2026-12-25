add_executable(lightroot
    main.cpp
    command_line.cpp
    command/verify.cpp
    command/worker.cpp
    command_line.hpp
    command/verify.hpp
    command/worker.hpp)
target_link_libraries(lightroot PRIVATE lightroot_compiler_options lr_spdlog
    lightroot::builder lightroot::base::fileio lightroot::base::checksum
    lightroot::profile lightroot::rootfs::validator lightroot::builder::assembly)
set_target_properties(lightroot PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${PROJECT_BINARY_DIR}")
