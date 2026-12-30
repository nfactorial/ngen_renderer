# Spec: build, platform. Behaviour changes go through them.
cmake_minimum_required(VERSION 3.24)

# Already in the build: a game, the root or another module added it first.
if (TARGET ngen_platform)
    return()
endif()

project(ngen_platform LANGUAGES CXX)

option(NGEN_BUILD_TESTS "Build the unit tests." ${PROJECT_IS_TOP_LEVEL})

include(../cmake/module.cmake)
ngen_add_needed_module(../core)

if (NGEN_BUILD_TESTS)
    enable_testing()
    include(../cmake/fetch_googletest.cmake)
endif()

add_library(ngen_platform STATIC
    source/fake_window.cpp
)
add_library(ngen::platform ALIAS ngen_platform)

target_include_directories(ngen_platform PUBLIC include)
target_link_libraries(ngen_platform PUBLIC ngen::core)

# The SDL3 implementation, SdlWindow, is a target of its own so that this one needs no SDL3.
add_subdirectory(sdl)

if (NGEN_BUILD_TESTS)
    add_subdirectory(tests)
endif()
