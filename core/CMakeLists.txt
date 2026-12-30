# Spec: build, core. Behaviour changes go through them.
cmake_minimum_required(VERSION 3.24)

# Already in the build: a game, the root or another module added it first.
if (TARGET ngen_core)
    return()
endif()

project(ngen_core LANGUAGES CXX)

option(NGEN_BUILD_TESTS "Build the unit tests." ${PROJECT_IS_TOP_LEVEL})

include(../cmake/module.cmake)

if (NGEN_BUILD_TESTS)
    enable_testing()
    include(../cmake/fetch_googletest.cmake)
endif()

add_library(ngen_core STATIC
    source/error.cpp
)
add_library(ngen::core ALIAS ngen_core)

target_include_directories(ngen_core PUBLIC include)
# Whatever links it needs C++23, a game's targets included.
target_compile_features(ngen_core PUBLIC cxx_std_23)

if (NGEN_BUILD_TESTS)
    add_subdirectory(tests)
endif()
