# Spec: material-build. Behaviour changes go through it.
# The project material_layout.cmake configures: materials built with LAYOUT_HEADER, and C++ sources that check their
# structs against the generated headers with ngen's macros. Each target is built only when named; the ones whose names
# start bad_ or whose sources are mismatched must fail.
cmake_minimum_required(VERSION 3.24)
project(ngen_material_layout_test LANGUAGES CXX)
set(CMAKE_CXX_STANDARD 23)

include(${NGEN_ROOT}/cmake/shaders.cmake)
include(${NGEN_ROOT}/cmake/materials.cmake)

# A material built with a layout header named after it.
function(addLayoutMaterial name material namespace)
    ngen_compile_material(${TEST_SHADERS}/materials/${material}.slang MODEL unlit OUTPUT ${name}.spv
                          LAYOUT_HEADER layouts/${name}.h LAYOUT_NAMESPACE ${namespace})
    add_custom_target(${name} DEPENDS ${CMAKE_CURRENT_BINARY_DIR}/${name}.spv)
endfunction()

# An object library of one source that includes the header `layout` writes, so building it checks the source.
function(addLayoutSource name source layout)
    add_library(${name} OBJECT ${source} ${CMAKE_CURRENT_BINARY_DIR}/layouts/${layout}.h)
    target_include_directories(${name} PRIVATE ${CMAKE_CURRENT_BINARY_DIR}/layouts
        ${NGEN_ROOT}/ngen_renderer/include ${NGEN_ROOT}/ngen_rhi/include ${NGEN_ROOT}/ngen_platform/include)
endfunction()

addLayoutMaterial(textured unlit_textured textured_layout)
addLayoutMaterial(pair layout_pair pair_layout)
addLayoutMaterial(texture_only unlit_texture_only texture_only_layout)
addLayoutMaterial(bad_buffer bad_layout_buffer buffer_layout)
addLayoutMaterial(bad_array bad_layout_array array_layout)
addLayoutMaterial(bad_texture_array bad_layout_texture_array texture_array_layout)
addLayoutMaterial(bad_struct bad_layout_struct struct_layout)

addLayoutSource(textured_matches textured_matches.cpp textured)
addLayoutSource(pair_matches pair_matches.cpp pair)
addLayoutSource(texture_only_matches texture_only_matches.cpp texture_only)
addLayoutSource(pair_swapped pair_swapped.cpp pair)
addLayoutSource(textured_extra_field textured_extra_field.cpp textured)
addLayoutSource(textured_wrong_index textured_wrong_index.cpp textured)
addLayoutSource(textured_unknown_field textured_unknown_field.cpp textured)
addLayoutSource(textured_unknown_texture textured_unknown_texture.cpp textured)

# Only the usage checks give one of LAYOUT_HEADER and LAYOUT_NAMESPACE alone, and their configure must fail on it.
if (DEFINED HEADER_WITHOUT_NAMESPACE)
    ngen_compile_material(${TEST_SHADERS}/materials/unlit_textured.slang MODEL unlit OUTPUT alone.spv
                          LAYOUT_HEADER alone.h)
endif()
if (DEFINED NAMESPACE_WITHOUT_HEADER)
    ngen_compile_material(${TEST_SHADERS}/materials/unlit_textured.slang MODEL unlit OUTPUT alone.spv
                          LAYOUT_NAMESPACE alone_layout)
endif()
