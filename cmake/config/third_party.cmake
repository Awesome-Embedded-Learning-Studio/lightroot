function(lightroot_find_third_parties)
    include(FetchContent)
    include("${CMAKE_CURRENT_FUNCTION_LIST_DIR}/../base/header_dependency.cmake")
    # CPM is FetchContent with a shared source cache; vendored so configuration never
    # downloads an unpinned build script. sha256 49a3bef91ceb65bb66d57255e12d1ffd22abc2f6408fa9fe4534c544a2f232aa
    include("${CMAKE_CURRENT_FUNCTION_LIST_DIR}/cpm/CPM.cmake")
    include("${CMAKE_CURRENT_FUNCTION_LIST_DIR}/third_party/system.cmake")
    include("${CMAKE_CURRENT_FUNCTION_LIST_DIR}/third_party/json.cmake")
    include("${CMAKE_CURRENT_FUNCTION_LIST_DIR}/third_party/spdlog.cmake")
    include("${CMAKE_CURRENT_FUNCTION_LIST_DIR}/third_party/tomlplusplus.cmake")
endfunction()
