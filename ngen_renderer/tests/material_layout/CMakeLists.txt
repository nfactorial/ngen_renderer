# Spec: material-build. Behaviour changes go through it.
# The project material_layout.cmake configures: materials built with LAYOUT_HEADER, and C++ sources that check their
# structs against the generated headers with ngen's macros. Each target is built only when named; the ones whose names
# start bad_ or whose sources are mismatched must fail.
cmake_minimum_required(VERSION 3.24)
project(ngen_material_layout_test LANGUAGES CXX)
set(CMAKE_CXX_STANDARD 23)

include(${NGEN_ROOT}/cmake/shaders.cmake)
include(${NGEN_ROOT}/cmake/materials.cmake)

# An unlit material built with a layout header named after it, from its source's path, or by its name among the test
# materials.
function(addLayoutMaterialAt name source namespace)
    ngen_compile_material(${source} MODEL unlit OUTPUT ${name}.spv
                          LAYOUT_HEADER layouts/${name}.h LAYOUT_NAMESPACE ${namespace})
    add_custom_target(${name} DEPENDS ${CMAKE_CURRENT_BINARY_DIR}/${name}.spv)
endfunction()
function(addLayoutMaterial name material namespace)
    addLayoutMaterialAt(${name} ${TEST_SHADERS}/materials/${material}.slang ${namespace})
endfunction()

# A material of the Standard model with no ParameterBlock.
ngen_compile_material(${TEST_SHADERS}/materials/standard_plain.slang MODEL standard OUTPUT no_block.spv
                      LAYOUT_HEADER layouts/no_block.h LAYOUT_NAMESPACE no_block_layout)
# A material of a model given by path, both named relative to this folder and with the machine's own separators, so the
# header's paths show they are given with forward slashes.
function(nativeRelativePath path result)
    cmake_path(RELATIVE_PATH path BASE_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR})
    cmake_path(NATIVE_PATH path native)
    set(${result} "${native}" PARENT_SCOPE)
endfunction()
nativeRelativePath(${TEST_SHADERS}/materials/test_model_material.slang modelMaterial)
nativeRelativePath(${TEST_SHADERS}/models/test_model.slang gameModel)
ngen_compile_material("${modelMaterial}" MODEL "${gameModel}" OUTPUT game_model.spv
                      LAYOUT_HEADER layouts/game_model.h LAYOUT_NAMESPACE game_model_layout)
add_custom_target(game_model DEPENDS ${CMAKE_CURRENT_BINARY_DIR}/game_model.spv)

# A material named with its drive letter in lower case, which is on the root's drive all the same.
if (WIN32)
    set(lowerDrive ${TEST_SHADERS}/materials/unlit_textured.slang)
    string(SUBSTRING "${lowerDrive}" 0 1 letter)
    string(SUBSTRING "${lowerDrive}" 1 -1 rest)
    string(TOLOWER "${letter}" letter)
    addLayoutMaterialAt(lower_drive "${letter}${rest}" lower_drive_layout)
endif()

# Given by the other-drive check alone: a letter that stands for a copy of the test shaders. A material there, and one
# here whose model is there.
if (DEFINED OTHER_DRIVE)
    addLayoutMaterialAt(far_material ${OTHER_DRIVE}/materials/unlit_textured.slang far_material_layout)
    ngen_compile_material(${TEST_SHADERS}/materials/test_model_material.slang
                          MODEL ${OTHER_DRIVE}/models/test_model.slang OUTPUT far_model.spv
                          LAYOUT_HEADER layouts/far_model.h LAYOUT_NAMESPACE far_model_layout)
    add_custom_target(far_model DEPENDS ${CMAKE_CURRENT_BINARY_DIR}/far_model.spv)
endif()

# The include folders a source including a generated header needs.
set(layoutIncludes ${CMAKE_CURRENT_BINARY_DIR}/layouts
    ${NGEN_ROOT}/ngen_renderer/include ${NGEN_ROOT}/ngen_rhi/include ${NGEN_ROOT}/ngen_platform/include)

# An object library of one source that includes the header `layout` writes, so building it checks the source.
function(addLayoutSource name source layout)
    add_library(${name} OBJECT ${source} ${CMAKE_CURRENT_BINARY_DIR}/layouts/${layout}.h)
    target_include_directories(${name} PRIVATE ${layoutIncludes})
endfunction()

addLayoutMaterial(textured unlit_textured textured_layout)
addLayoutMaterial(pair layout_pair pair_layout)
addLayoutMaterial(texture_only unlit_texture_only texture_only_layout)
addLayoutMaterial(every_kind layout_every_kind every_kind_layout)
addLayoutMaterial(values layout_values values_layout)
addLayoutMaterial(buffer layout_buffer buffer_layout)
addLayoutMaterial(array layout_array array_layout)
addLayoutMaterial(texture_array layout_texture_array texture_array_layout)
addLayoutMaterial(readable_not_a_struct layout_not_a_struct readable_not_a_struct_layout)
# The blocks ngen cannot bind (block_failures.cmake).
foreach (name IN ITEMS rw_buffer rw_texture unbounded array_of_arrays struct mixed_struct multisample constant_buffer
                       not_a_struct)
    addLayoutMaterial(bad_block_${name} bad_block_${name} ${name}_layout)
endforeach()

addLayoutSource(textured_matches textured_matches.cpp textured)
addLayoutSource(no_block_matches no_block_matches.cpp no_block)
add_executable(shared_header shared_header_main.cpp shared_header_other.cpp
    ${CMAKE_CURRENT_BINARY_DIR}/layouts/textured.h)
add_custom_command(TARGET shared_header POST_BUILD COMMAND shared_header)
target_include_directories(shared_header PRIVATE ${layoutIncludes})
addLayoutSource(pair_matches pair_matches.cpp pair)
addLayoutSource(texture_only_matches texture_only_matches.cpp texture_only)
addLayoutSource(pair_swapped pair_swapped.cpp pair)
addLayoutSource(textured_extra_field textured_extra_field.cpp textured)
addLayoutSource(textured_wrong_index textured_wrong_index.cpp textured)
addLayoutSource(textured_unknown_field textured_unknown_field.cpp textured)
addLayoutSource(textured_unknown_texture textured_unknown_texture.cpp textured)
foreach (name IN ITEMS matches wrong_kind wrong_count wrong_dimension)
    addLayoutSource(every_kind_${name} every_kind_${name}.cpp every_kind)
endforeach()

# Only the usage checks give one of LAYOUT_HEADER and LAYOUT_NAMESPACE alone, and their configure must fail on it.
if (DEFINED HEADER_WITHOUT_NAMESPACE)
    ngen_compile_material(${TEST_SHADERS}/materials/unlit_textured.slang MODEL unlit OUTPUT alone.spv
                          LAYOUT_HEADER alone.h)
endif()
if (DEFINED NAMESPACE_WITHOUT_HEADER)
    ngen_compile_material(${TEST_SHADERS}/materials/unlit_textured.slang MODEL unlit OUTPUT alone.spv
                          LAYOUT_NAMESPACE alone_layout)
endif()
