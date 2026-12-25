lightroot_library(lightroot_ext2 image::ext2 ext2.cpp)
target_link_libraries(lightroot_ext2 PRIVATE lightroot::base::process lightroot::base::fileio
    lightroot::base::linux)
