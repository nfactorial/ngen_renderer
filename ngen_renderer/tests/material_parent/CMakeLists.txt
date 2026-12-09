# Spec: material. Behaviour changes go through it.
# A project that adds ngen with add_subdirectory and builds a material through ngen_compile_material, from
# material_parent.cmake.
cmake_minimum_required(VERSION 3.24)
project(ngen_material_parent_test LANGUAGES CXX)

add_subdirectory(${NGEN_SOURCE_DIR} ngen)

ngen_compile_material(${TEST_SHADERS}/materials/unlit_textured.slang MODEL unlit OUTPUT parent_material.spv)
add_custom_target(parent_material DEPENDS ${CMAKE_CURRENT_BINARY_DIR}/parent_material.spv)
