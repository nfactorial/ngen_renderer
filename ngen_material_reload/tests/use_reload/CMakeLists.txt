# Spec: material-reload. Behaviour changes go through it.
# A project that adds ngen with add_subdirectory, from use_reload.cmake.
cmake_minimum_required(VERSION 3.24)
project(ngen_use_reload_test LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

add_subdirectory(${NGEN_SOURCE_DIR} ngen)
add_subdirectory(game)
