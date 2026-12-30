# Spec: material-reload. Behaviour changes go through it.
# A project that adds the graphics module with add_subdirectory, from use_reload.cmake.
cmake_minimum_required(VERSION 3.24)
project(ngen_use_reload_test LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

add_subdirectory(${NGEN_GRAPHICS_DIRECTORY} ngen)
add_subdirectory(game)
