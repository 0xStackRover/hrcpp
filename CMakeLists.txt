# Optional: include/hrcpp.h works on its own.
cmake_minimum_required(VERSION 3.16)
project(hrcpp VERSION 0.3.0 LANGUAGES CXX)

if(NOT CMAKE_SYSTEM_NAME STREQUAL "Linux")
    message(FATAL_ERROR "hrcpp supports Linux only")
endif()

# The command, example and test are off when hrcpp is part of another project.
if(CMAKE_CURRENT_SOURCE_DIR STREQUAL CMAKE_SOURCE_DIR)
    set(HRCPP_IS_TOP_LEVEL ON)
else()
    set(HRCPP_IS_TOP_LEVEL OFF)
endif()
option(HRCPP_BUILD_TOOL "Build the hrcpp command" ${HRCPP_IS_TOP_LEVEL})
option(HRCPP_BUILD_EXAMPLE "Build the hrcpp example" ${HRCPP_IS_TOP_LEVEL})
option(HRCPP_BUILD_TESTS "Build the hrcpp test" ${HRCPP_IS_TOP_LEVEL})

include(GNUInstallDirs)
include(CMakePackageConfigHelpers)
find_package(Threads REQUIRED)

add_library(hrcpp INTERFACE)
add_library(hrcpp::hrcpp ALIAS hrcpp)
target_include_directories(hrcpp INTERFACE
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
    $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>)
target_compile_features(hrcpp INTERFACE cxx_std_11)
target_link_libraries(hrcpp INTERFACE Threads::Threads ${CMAKE_DL_LIBS})

if(HRCPP_BUILD_TOOL)
    add_executable(hrcpp_cli tools/hrcpp.cpp)
    set_target_properties(hrcpp_cli PROPERTIES OUTPUT_NAME hrcpp)
    target_link_libraries(hrcpp_cli PRIVATE hrcpp::hrcpp)
    install(TARGETS hrcpp_cli)
endif()

if(HRCPP_BUILD_EXAMPLE)
    add_executable(hrcpp_example example/main.cpp)
    target_link_libraries(hrcpp_example PRIVATE hrcpp::hrcpp)
    target_compile_definitions(hrcpp_example PRIVATE
        HRCPP_EXAMPLE_DIR="${CMAKE_CURRENT_SOURCE_DIR}/example/game")
endif()

if(HRCPP_BUILD_TESTS)
    enable_testing()
    add_executable(reload_test test/reload_test.cpp)
    target_link_libraries(reload_test PRIVATE hrcpp::hrcpp)
    target_compile_definitions(reload_test PRIVATE HRCPP_ROOT="${CMAKE_CURRENT_SOURCE_DIR}/include")
    add_test(NAME reload_test COMMAND reload_test)
    if(CMAKE_SYSTEM_PROCESSOR STREQUAL "x86_64")
        add_executable(patch_test test/patch_test.cpp)
        target_link_libraries(patch_test PRIVATE hrcpp::hrcpp)
        add_test(NAME patch_test COMMAND patch_test)
    endif()
    if(HRCPP_BUILD_TOOL)
        add_test(NAME cli_test COMMAND ${CMAKE_CURRENT_SOURCE_DIR}/test/cli_test.sh $<TARGET_FILE:hrcpp_cli>)
    endif()
endif()

set(HRCPP_CMAKE_DIR ${CMAKE_INSTALL_LIBDIR}/cmake/hrcpp)
install(FILES include/hrcpp.h DESTINATION ${CMAKE_INSTALL_INCLUDEDIR})
install(TARGETS hrcpp EXPORT hrcppTargets)
install(EXPORT hrcppTargets NAMESPACE hrcpp:: DESTINATION ${HRCPP_CMAKE_DIR})
write_basic_package_version_file(hrcppConfigVersion.cmake
    COMPATIBILITY SameMinorVersion ARCH_INDEPENDENT)
install(FILES cmake/hrcppConfig.cmake ${CMAKE_CURRENT_BINARY_DIR}/hrcppConfigVersion.cmake
    DESTINATION ${HRCPP_CMAKE_DIR})
configure_file(cmake/hrcpp.pc.in hrcpp.pc @ONLY)
install(FILES ${CMAKE_CURRENT_BINARY_DIR}/hrcpp.pc DESTINATION ${CMAKE_INSTALL_DATADIR}/pkgconfig)
