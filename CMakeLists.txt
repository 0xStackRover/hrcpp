cmake_minimum_required(VERSION 3.16)
project(hrcpp LANGUAGES CXX)

find_package(Threads REQUIRED)

add_library(hrcpp HRLib/src/HotReloader.cpp)
add_library(hrcpp::hrcpp ALIAS hrcpp)
target_include_directories(hrcpp PUBLIC HRLib/include)
target_compile_features(hrcpp PUBLIC cxx_std_17)
target_link_libraries(hrcpp PRIVATE Threads::Threads ${CMAKE_DL_LIBS})
set_target_properties(hrcpp PROPERTIES WINDOWS_EXPORT_ALL_SYMBOLS ON)
target_compile_definitions(hrcpp PRIVATE
    HRCPP_CXX="${CMAKE_CXX_COMPILER}"
    HRCPP_INCLUDE_DIR="${CMAKE_CURRENT_SOURCE_DIR}/HRLib/include")
if(MSVC)
    # shortcut: x64 only; pick vcvarsarm64.bat when ARM builds are needed.
    string(REGEX REPLACE "/VC/Tools/.*" "/VC/Auxiliary/Build/vcvars64.bat" HRCPP_VCVARS "${CMAKE_CXX_COMPILER}")
    target_compile_definitions(hrcpp PRIVATE HRCPP_VCVARS="${HRCPP_VCVARS}")
endif()

if(CMAKE_CURRENT_SOURCE_DIR STREQUAL CMAKE_SOURCE_DIR)
    add_executable(HRRuntime HRRuntime/src/main.cpp)
    target_link_libraries(HRRuntime PRIVATE hrcpp)
    target_compile_definitions(HRRuntime PRIVATE HRTEST_DIR="${CMAKE_CURRENT_SOURCE_DIR}/HRTest/src")

    enable_testing()
    add_executable(reload_test HRLib/tests/reload_test.cpp)
    target_link_libraries(reload_test PRIVATE hrcpp)
    add_test(NAME reload_test COMMAND reload_test)
endif()
