find_package(nlohmann_json 3.10 QUIET CONFIG)
lightroot_header(lr_json nlohmann_json::nlohmann_json JSON_INCLUDE_DIR nlohmann/json.hpp
    https://raw.githubusercontent.com/nlohmann/json/v3.12.0/single_include/nlohmann/json.hpp
    aaf127c04cb31c406e5b04a63f1ae89369fccde6d8fa7cdda1ed4f32dfc5de63)
