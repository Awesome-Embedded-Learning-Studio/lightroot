lightroot_library(lightroot_apt distribution::apt apt.cpp)
target_link_libraries(lightroot_apt
    PUBLIC lightroot::profile nlohmann_json::nlohmann_json
    PUBLIC lightroot::base::process
    PRIVATE lightroot::base::fileio lightroot::base::checksum)
