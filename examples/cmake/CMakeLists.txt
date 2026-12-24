# Nothing to install: CMake downloads hrcpp.  cmake -S . -B build && cmake --build build --target watch
cmake_minimum_required(VERSION 3.16)
project(app CXX)

include(FetchContent)
set(HRCPP_BUILD_TOOL ON)
FetchContent_Declare(hrcpp
    GIT_REPOSITORY https://github.com/0xStackRover/hrcpp
    GIT_TAG master) # latest
FetchContent_MakeAvailable(hrcpp)

add_executable(app src/main.cpp)

add_custom_target(watch
    COMMAND hrcpp_cli -w ${CMAKE_SOURCE_DIR}/src
            -b "${CMAKE_COMMAND} --build ${CMAKE_BINARY_DIR} --target app"
            -- $<TARGET_FILE:app>
    DEPENDS hrcpp_cli USES_TERMINAL VERBATIM)
