cmake_minimum_required(VERSION 3.21)

project(SimpleVideoCutter
    VERSION 0.9.10
    DESCRIPTION "Minimal desktop application that cuts a fragment out of a video on keyframes, without re-encoding"
    HOMEPAGE_URL "https://github.com/andrew2020wit/simple-video-cutter"
    LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

find_package(Qt6 6.8 REQUIRED COMPONENTS Core Gui OpenGL Qml Quick QuickControls2 Test)
qt_standard_project_setup(REQUIRES 6.8)
qt_policy(SET QTP0004 NEW)

include(cmake/Dependencies.cmake)

if(MSVC)
    add_compile_options(/W4 /utf-8 /permissive-)
else()
    add_compile_options(-Wall -Wextra -Wpedantic)
endif()

add_subdirectory(src/core)
add_subdirectory(src/media)
add_subdirectory(src/app)

enable_testing()
add_subdirectory(tests)
