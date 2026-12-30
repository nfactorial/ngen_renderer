# Spec: material-reload. Behaviour changes go through it.
# A project that adds the graphics module with add_subdirectory, from reload_parent.cmake.
cmake_minimum_required(VERSION 3.24)
project(ngen_reload_parent_test LANGUAGES CXX)

add_subdirectory(${NGEN_GRAPHICS_DIRECTORY} ngen)
add_subdirectory(game)
