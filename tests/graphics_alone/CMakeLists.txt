# Spec: build. Behaviour changes go through it.
# A game that adds only the graphics module, from graphics_alone.cmake.
cmake_minimum_required(VERSION 3.24)
project(ngen_graphics_alone_test LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

add_subdirectory(${NGEN_GRAPHICS_DIRECTORY} ngen/graphics)
add_subdirectory(game)
