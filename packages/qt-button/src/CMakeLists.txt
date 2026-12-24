cmake_minimum_required(VERSION 3.21)
project(qt-button LANGUAGES CXX)

find_package(Qt6 6.9 REQUIRED COMPONENTS Widgets)
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTOUIC ON)
set(CMAKE_AUTORCC ON)

add_executable(qt-button main.cpp window.cpp window.h window.ui resources.qrc)
target_compile_features(qt-button PRIVATE cxx_std_17)
target_link_libraries(qt-button PRIVATE Qt6::Widgets)
install(TARGETS qt-button RUNTIME DESTINATION bin)
