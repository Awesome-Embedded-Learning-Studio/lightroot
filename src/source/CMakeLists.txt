lightroot_library(lightroot_source source source.cpp)
target_link_libraries(lightroot_source
    PUBLIC lightroot::base::network
    PRIVATE lightroot::base::checksum LibArchive::LibArchive)
