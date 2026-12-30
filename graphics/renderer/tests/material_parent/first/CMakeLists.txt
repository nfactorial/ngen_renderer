# Spec: material-build. Behaviour changes go through it.
# A project of its own, so that its root is not the top project's, which the layout header's paths are from.
project(ngen_material_parent_first LANGUAGES NONE)
ngen_compile_material(${TEST_SHADERS}/materials/unlit_textured.slang MODEL unlit OUTPUT first_material.spv
                      LAYOUT_HEADER first_material.h LAYOUT_NAMESPACE first_material_layout)
add_custom_target(first_material DEPENDS ${CMAKE_CURRENT_BINARY_DIR}/first_material.spv)
