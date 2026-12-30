# Spec: material-reload. Behaviour changes go through it.
# A project that adds ngen with add_subdirectory, from reload_parent.cmake.
cmake_minimum_required(VERSION 3.24)
project(ngen_reload_parent_test LANGUAGES CXX)

add_subdirectory(${NGEN_SOURCE_DIR} ngen)
add_subdirectory(game)
