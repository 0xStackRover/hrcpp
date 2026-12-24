# Installed to <prefix>/share/cmake/hrcpp, by CMake or by install.sh.
include(CMakeFindDependencyMacro)
find_dependency(Threads)
if(NOT TARGET hrcpp::hrcpp)
    get_filename_component(_hrcpp_prefix "${CMAKE_CURRENT_LIST_DIR}/../../.." ABSOLUTE)
    add_library(hrcpp::hrcpp INTERFACE IMPORTED)
    set_target_properties(hrcpp::hrcpp PROPERTIES
        INTERFACE_INCLUDE_DIRECTORIES "${_hrcpp_prefix}/include"
        INTERFACE_COMPILE_FEATURES cxx_std_11
        INTERFACE_LINK_LIBRARIES "Threads::Threads;${CMAKE_DL_LIBS}")
endif()
