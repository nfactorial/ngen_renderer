# Spec: material-build. Behaviour changes go through it.
ngen_compile_material(${TEST_SHADERS}/materials/unlit_textured.slang MODEL unlit OUTPUT first_material.spv)
add_custom_target(first_material DEPENDS ${CMAKE_CURRENT_BINARY_DIR}/first_material.spv)
