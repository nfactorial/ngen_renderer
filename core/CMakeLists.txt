cmake_minimum_required(VERSION 3.24)

project(ngen_core LANGUAGES CXX)

# Tests are built only when ngen_core is the top-level project, not when a module fetches it.
option(NGEN_CORE_BUILD_TESTS "Build ngen_core's unit tests." ${PROJECT_IS_TOP_LEVEL})

if (PROJECT_IS_TOP_LEVEL)
    set(CMAKE_CXX_STANDARD 23)
    set(CMAKE_CXX_STANDARD_REQUIRED ON)
    set(CMAKE_CXX_EXTENSIONS OFF)
endif()

add_library(ngen_core STATIC
    source/error.cpp
)
add_library(ngen::core ALIAS ngen_core)

target_include_directories(ngen_core PUBLIC include)
target_compile_features(ngen_core PUBLIC cxx_std_23)

if (NGEN_CORE_BUILD_TESTS)
    include(cmake/dependencies.cmake)
    enable_testing()
    add_subdirectory(tests)
endif()
