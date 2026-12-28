# Optional: include/hrcpp.h works on its own.
cmake_minimum_required(VERSION 3.16)
project(hrcpp VERSION 0.8.0 LANGUAGES CXX)

if(NOT CMAKE_SYSTEM_NAME STREQUAL "Linux")
    message(FATAL_ERROR "hrcpp supports Linux only")
endif()

# The command and tests are off when hrcpp is part of another project.
if(CMAKE_CURRENT_SOURCE_DIR STREQUAL CMAKE_SOURCE_DIR)
    set(HRCPP_IS_TOP_LEVEL ON)
else()
    set(HRCPP_IS_TOP_LEVEL OFF)
endif()
option(HRCPP_BUILD_TOOL "Build the hrcpp command" ${HRCPP_IS_TOP_LEVEL})
option(HRCPP_BUILD_TESTS "Build the hrcpp test" ${HRCPP_IS_TOP_LEVEL})

option(HRCPP_INSTALL "Add hrcpp to 'cmake --install'" ${HRCPP_IS_TOP_LEVEL})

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
    if(HRCPP_INSTALL)
        install(TARGETS hrcpp_cli)
    endif()

    # Loaded into a running program. Hidden symbols: it must not clash with the program's own copy.
    add_library(hrcpp_agent MODULE tools/agent.cpp)
    target_link_libraries(hrcpp_agent PRIVATE hrcpp::hrcpp)
    set_target_properties(hrcpp_agent PROPERTIES CXX_VISIBILITY_PRESET hidden VISIBILITY_INLINES_HIDDEN ON)
    target_link_options(hrcpp_agent PRIVATE -Wl,-Bsymbolic)
    # Beside the command, wherever the parent project puts programs and libraries.
    set_target_properties(hrcpp_agent PROPERTIES LIBRARY_OUTPUT_DIRECTORY $<TARGET_FILE_DIR:hrcpp_cli>)
    # A C++ library of its own: the agent starts before a program's own operator new is ready.
    include(CheckCXXSourceCompiles)
    set(CMAKE_REQUIRED_LINK_OPTIONS -static-libstdc++)
    check_cxx_source_compiles("#include <iostream>\nint main() { std::cout << 1; }" HRCPP_STATIC_LIBSTDCXX)
    unset(CMAKE_REQUIRED_LINK_OPTIONS)
    if(HRCPP_STATIC_LIBSTDCXX)
        target_link_options(hrcpp_agent PRIVATE -static-libstdc++ -Wl,--exclude-libs,ALL)
    endif()
    add_dependencies(hrcpp_cli hrcpp_agent)
    file(RELATIVE_PATH HELPER_DIR ${CMAKE_INSTALL_FULL_BINDIR} ${CMAKE_INSTALL_FULL_LIBDIR}/hrcpp)
    target_compile_definitions(hrcpp_cli PRIVATE HRCPP_HELPER_DIR="${HELPER_DIR}")
    if(HRCPP_INSTALL)
        install(TARGETS hrcpp_agent LIBRARY DESTINATION ${CMAKE_INSTALL_LIBDIR}/hrcpp)
    endif()
endif()

if(HRCPP_BUILD_TESTS)
    enable_testing()
    set(HRCPP_TESTS unit reload build_command soak)
    if(CMAKE_SYSTEM_PROCESSOR STREQUAL "x86_64")
        list(APPEND HRCPP_TESTS patch)
    endif()
    foreach(name IN LISTS HRCPP_TESTS)
        add_executable(${name}_test test/${name}_test.cpp)
        target_link_libraries(${name}_test PRIVATE hrcpp::hrcpp)
        add_test(NAME ${name}_test COMMAND ${name}_test)
    endforeach()
    target_compile_definitions(reload_test PRIVATE HRCPP_ROOT="${CMAKE_CURRENT_SOURCE_DIR}/include")
    if(HRCPP_BUILD_TOOL)
        add_test(NAME examples_test COMMAND ${CMAKE_CURRENT_SOURCE_DIR}/test/examples_test.sh)
        if(CMAKE_SYSTEM_PROCESSOR STREQUAL "x86_64")
            add_test(NAME program_test
                COMMAND ${CMAKE_CURRENT_SOURCE_DIR}/test/program_test.sh $<TARGET_FILE:hrcpp_cli>)
            add_test(NAME setup_test
                COMMAND ${CMAKE_CURRENT_SOURCE_DIR}/test/setup_test.sh $<TARGET_FILE:hrcpp_cli>)
            add_test(NAME engine_test
                COMMAND ${CMAKE_CURRENT_SOURCE_DIR}/test/engine_test.sh $<TARGET_FILE:hrcpp_cli>)
            add_test(NAME edits_test
                COMMAND ${CMAKE_CURRENT_SOURCE_DIR}/test/edits_test.sh $<TARGET_FILE:hrcpp_cli>)
            set_tests_properties(edits_test PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 600)
        endif()
        add_test(NAME cli_test COMMAND ${CMAKE_CURRENT_SOURCE_DIR}/test/cli_test.sh $<TARGET_FILE:hrcpp_cli>)
    endif()
endif()

if(NOT HRCPP_INSTALL)
    return()
endif()
set(HRCPP_CMAKE_DIR ${CMAKE_INSTALL_DATADIR}/cmake/hrcpp)
install(FILES include/hrcpp.h DESTINATION ${CMAKE_INSTALL_INCLUDEDIR})
write_basic_package_version_file(hrcppConfigVersion.cmake
    COMPATIBILITY SameMinorVersion ARCH_INDEPENDENT)
install(FILES cmake/hrcppConfig.cmake ${CMAKE_CURRENT_BINARY_DIR}/hrcppConfigVersion.cmake
    DESTINATION ${HRCPP_CMAKE_DIR})
configure_file(cmake/hrcpp.pc.in hrcpp.pc @ONLY)
install(FILES ${CMAKE_CURRENT_BINARY_DIR}/hrcpp.pc DESTINATION ${CMAKE_INSTALL_DATADIR}/pkgconfig)
