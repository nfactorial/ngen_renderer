# Spec: material-build. Behaviour changes go through it.
# A project that adds the graphics module with add_subdirectory and builds materials through ngen_compile_material from two sibling
# subdirectories, from material_parent.cmake.
cmake_minimum_required(VERSION 3.24)
project(ngen_material_parent_test LANGUAGES CXX)

add_subdirectory(${NGEN_GRAPHICS_DIRECTORY} ngen)
add_subdirectory(first)
add_subdirectory(second)

add_custom_target(parent_materials)
add_dependencies(parent_materials first_material second_material)
