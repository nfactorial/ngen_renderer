# Spec: material-build. Behaviour changes go through it.
# The project material_build.cmake configures: ngen_compile_material and ngen_compile_slang_module from a copy of the
# renderer's cmake and shader folders (NGEN_COPY) and of the test shaders (TEST_SHADERS), so a test can touch the sources
# without touching ngen's own. Each target is built only when named.
cmake_minimum_required(VERSION 3.24)
project(ngen_material_build_test LANGUAGES NONE)

include(${NGEN_GRAPHICS_CMAKE_DIRECTORY}/shaders.cmake)
include(${NGEN_COPY}/cmake/materials.cmake)

function(addMaterial name material model)
    ngen_compile_material(${TEST_SHADERS}/${material} MODEL ${model} OUTPUT ${name}.spv)
    add_custom_target(${name} DEPENDS ${CMAKE_CURRENT_BINARY_DIR}/${name}.spv)
endfunction()

addMaterial(unlit_textured materials/unlit_textured.slang unlit)
addMaterial(test_model_material materials/test_model_material.slang ${TEST_SHADERS}/models/test_model.slang)
# A material importing a helper in a subfolder, which imports a second helper.
addMaterial(unlit_helpers materials/unlit_helpers.slang unlit)
# A game's model importing a helper kept beside it.
addMaterial(helped_model_material materials/helped_model_material.slang ${TEST_SHADERS}/models/helped_model.slang)
# Game shading models that each omit one member of IShadingModel.
foreach (name IN ITEMS no_surface no_id no_deferrable)
    addMaterial(bad_${name} materials/bad_${name}_material.slang ${TEST_SHADERS}/models/bad_${name}.slang)
endforeach()
# A block of one texture and no values, which passes the set 2 check.
addMaterial(unlit_texture_only materials/unlit_texture_only.slang unlit)
# Materials with a resource or value outside their one ParameterBlock at set 2, each of which must fail the build.
foreach (name IN ITEMS texture_set0 loose_texture second_block loose_value loose_struct push_constant)
    addMaterial(bad_${name} materials/bad_${name}.slang unlit)
endforeach()
# Materials whose blocks hold only what ngen can bind, and ones holding something it cannot (block_failures.cmake).
foreach (name IN ITEMS every_kind values buffer array texture_array not_a_struct)
    addMaterial(layout_${name} materials/layout_${name}.slang unlit)
endforeach()
foreach (name IN ITEMS rw_buffer rw_texture unbounded array_of_arrays struct mixed_struct multisample constant_buffer
                       not_a_struct)
    addMaterial(bad_block_${name} materials/bad_block_${name}.slang unlit)
endforeach()
# Materials with a specialization constant of their own, each of which must fail the build.
foreach (name IN ITEMS constant constant_id constant_name)
    addMaterial(bad_${name} materials/bad_${name}.slang unlit)
endforeach()
addMaterial(no_export materials/no_export.slang unlit)
# Only the model_path check gives BAD_MODEL, and its configure must fail on it.
if (DEFINED BAD_MODEL)
    addMaterial(bad_model materials/unlit_textured.slang ${BAD_MODEL})
endif()

# A module with an indirect import and an include, for the helper's own rebuild check.
ngen_compile_slang_module(${TEST_SHADERS}/modules/chain_top.slang OUTPUT chain_top.slang-module
                          IMPORT_PATH ${TEST_SHADERS}/modules)
add_custom_target(chain_top DEPENDS ${CMAKE_CURRENT_BINARY_DIR}/chain_top.slang-module)
