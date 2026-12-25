add_executable(proto_tests proto.cpp)
target_link_libraries(proto_tests PRIVATE lightroot_compiler_options
    lightroot::profile lightroot::distribution::apt lightroot::rootfs::assembler
    lightroot::rootfs::validator
    lightroot::base::fileio lightroot::base::linux lightroot::base::process lightroot::base::network
    nlohmann_json::nlohmann_json)
add_test(NAME prototype COMMAND proto_tests WORKING_DIRECTORY "${PROJECT_SOURCE_DIR}")

find_package(Python3 3.9 QUIET COMPONENTS Interpreter)
if(Python3_Interpreter_FOUND)
    add_test(NAME header-dependencies COMMAND "${Python3_EXECUTABLE}" -B
        "${CMAKE_CURRENT_SOURCE_DIR}/dependencies.py" "${CMAKE_COMMAND}")
    add_test(NAME native COMMAND "${Python3_EXECUTABLE}"
        "${CMAKE_CURRENT_SOURCE_DIR}/native.py" $<TARGET_FILE:lightroot>)
    add_test(NAME native-cache COMMAND "${Python3_EXECUTABLE}"
        "${CMAKE_CURRENT_SOURCE_DIR}/cache.py" $<TARGET_FILE:lightroot>)
    add_test(NAME native-sdk COMMAND "${Python3_EXECUTABLE}"
        "${CMAKE_CURRENT_SOURCE_DIR}/sdk.py" $<TARGET_FILE:lightroot>)
    add_test(NAME assembly COMMAND "${Python3_EXECUTABLE}"
        "${CMAKE_CURRENT_SOURCE_DIR}/assembly.py" $<TARGET_FILE:lightroot>)
    add_test(NAME assembly-ext2 COMMAND "${Python3_EXECUTABLE}"
        "${CMAKE_CURRENT_SOURCE_DIR}/assembly.py" $<TARGET_FILE:lightroot> --ext2)
    set_tests_properties(assembly-ext2 PROPERTIES SKIP_REGULAR_EXPRESSION "skipped '")
    if(Python3_VERSION VERSION_GREATER_EQUAL 3.11)
        set(validator "${PROJECT_SOURCE_DIR}/tools/validate")
        add_test(NAME toml-examples COMMAND "${Python3_EXECUTABLE}" "${validator}" --strict-order
            WORKING_DIRECTORY "${PROJECT_SOURCE_DIR}")
        add_test(NAME toml-validator COMMAND "${Python3_EXECUTABLE}" -m unittest discover -s tests
            WORKING_DIRECTORY "${validator}")
        set_tests_properties(toml-validator PROPERTIES ENVIRONMENT "PYTHONPATH=${validator}/src")
    endif()
endif()

# One positional PROFILE; help never advertises the internal worker.
add_test(NAME cli-help COMMAND $<TARGET_FILE:lightroot> --help)
add_test(NAME cli-short-help COMMAND $<TARGET_FILE:lightroot> -h)
add_test(NAME cli-no-args COMMAND $<TARGET_FILE:lightroot>)
set_tests_properties(cli-help cli-short-help cli-no-args PROPERTIES
    PASS_REGULAR_EXPRESSION "PROFILE"
    FAIL_REGULAR_EXPRESSION "--worker")

# Bad arguments: nonzero exit plus the expected parse keyword (cli_error.cmake).
function(lightroot_cli_error name args keyword)
    add_test(NAME "cli-${name}" COMMAND "${CMAKE_COMMAND}"
        "-DBIN=$<TARGET_FILE:lightroot>" "-DARGS=${args}" "-DKEYWORD=${keyword}"
        -P "${CMAKE_CURRENT_SOURCE_DIR}/cli_error.cmake")
endfunction()

# Fixtures: the sample Debian profile with one appended mode section, plus
# plain profile paths for argument errors. Nothing here touches APT.
set(cli_fixture "${CMAKE_CURRENT_BINARY_DIR}/cli-fixture")
file(MAKE_DIRECTORY "${cli_fixture}/out")
file(READ "${PROJECT_SOURCE_DIR}/config/debian/trixie.toml" trixie_toml)
file(WRITE "${cli_fixture}/p.toml" "${trixie_toml}")
file(WRITE "${cli_fixture}/q.toml" "${trixie_toml}")
file(WRITE "${cli_fixture}/existing-output.toml"
    "${trixie_toml}\n[build]\noutput = \"${cli_fixture}/out\"\n")
file(WRITE "${cli_fixture}/missing-archive.toml"
    "${trixie_toml}\n[verify]\narchive = \"${cli_fixture}/no-such.tar\"\n")

lightroot_cli_error(two-profiles "${cli_fixture}/p.toml;${cli_fixture}/q.toml" "Expected one profile")
lightroot_cli_error(missing-profile "${cli_fixture}/missing.toml" "missing.toml")
lightroot_cli_error(profile-directory "${cli_fixture}" "Expected a profile file")
lightroot_cli_error(worker-without-path "--worker" "Invalid worker invocation")
lightroot_cli_error(unknown-option "--config" "--config")
lightroot_cli_error(old-build-subcommand "build;${cli_fixture}/p.toml" "Expected one profile")
lightroot_cli_error(old-verify-subcommand "verify;${cli_fixture}/p.toml" "Expected one profile")

# A build whose output directory already exists must be refused before
# any APT step runs: exit 1 and the refusing message, never a build.
lightroot_cli_error(refuse-existing-output "${cli_fixture}/existing-output.toml" "Refusing")

# A verify naming an archive that does not exist fails on that file, not
# on the network.
lightroot_cli_error(verify-missing-archive "${cli_fixture}/missing-archive.toml"
    "Rootfs archive not found")

foreach(profile IN ITEMS standard no-man)
    foreach(distro IN ITEMS debian-trixie ubuntu-noble)
        set(sample "${LIGHTROOT_SAMPLES}/${profile}/${distro}-amd64")
        if(EXISTS "${sample}/rootfs.tar" AND EXISTS "${sample}/packages.tsv" AND EXISTS "${sample}/build.json")
            string(REPLACE "-" "/" config "${distro}")
            add_test(NAME "${distro}-${profile}" COMMAND proto_tests "${sample}" "config/${config}.toml"
                WORKING_DIRECTORY "${PROJECT_SOURCE_DIR}")
        endif()
    endforeach()
endforeach()
