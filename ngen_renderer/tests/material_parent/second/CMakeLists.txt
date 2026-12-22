# Spec: material-build. Behaviour changes go through it.
ngen_compile_material(${TEST_SHADERS}/materials/standard_plain.slang MODEL standard OUTPUT second_material.spv)
add_custom_target(second_material DEPENDS ${CMAKE_CURRENT_BINARY_DIR}/second_material.spv)
