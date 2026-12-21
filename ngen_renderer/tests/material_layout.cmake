# Spec: material-build. Behaviour changes go through it.
# Builds materials with LAYOUT_HEADER in material_layout's project, and C++ sources that check their structs against the
# headers, and checks one behaviour, named by CHECK:
# - matches: structs agreeing with the layouts compile with every macro, and the header gives the layout's values.
# - rewrite: the header is written again, with the new layout, when the material changes and its SPIR-V is linked again.
# - mismatches: a struct with its fields swapped, one with an extra field that changes its size, a texture checked at the
#   wrong index, and a field or texture the material lacks each fail the build, the compiler output naming the field or
#   texture.
# - unsupported: a block holding a StructuredBuffer, an array of textures, a Texture2DArray, or a struct with a texture
#   in it fails the build naming the field, and leaves no SPIR-V.
# - usage: LAYOUT_HEADER without LAYOUT_NAMESPACE, and the reverse, each stop configure with the function's usage.
# Run with: cmake -DCHECK=<check> -DSOURCE_ROOT=<ngen> -DWORK_DIR=<dir> -DSLANGC=<slangc> and child_project.cmake's
#           variables (CXX_COMPILER included) -P material_layout.cmake
file(REMOVE_RECURSE "${WORK_DIR}")
set(testShaders "${SOURCE_ROOT}/ngen_renderer/tests/shaders")
include("${CMAKE_CURRENT_LIST_DIR}/child_project.cmake")

set(PROJECT_DIRECTORY "${SOURCE_ROOT}/ngen_renderer/tests/material_layout")
set(PROJECT_ARGUMENTS -DNGEN_ROOT=${SOURCE_ROOT} -DTEST_SHADERS=${testShaders} -DSLANGC_EXECUTABLE=${SLANGC})
# Not every target writes a SPIR-V (the C++ sources are object libraries), so EXPECT_SPIRV is left off.

if (CHECK STREQUAL "usage")
    foreach (variable IN ITEMS HEADER_WITHOUT_NAMESPACE NAMESPACE_WITHOUT_HEADER)
        configureProject(-D${variable}=ON)
        if (configureResult EQUAL 0)
            message(FATAL_ERROR "Configuring with ${variable} succeeded; it must fail:\n${configureOutput}")
        endif()
        # CMake wraps the message's lines, so compare with the whitespace collapsed.
        string(REGEX REPLACE "[ \n]+" " " flat "${configureOutput}")
        if (NOT flat MATCHES "ngen_compile_material\\(<material.slang> MODEL .* \\[LAYOUT_HEADER <file.h> LAYOUT_NAMESPACE <name>\\]\\)")
            message(FATAL_ERROR "The message for ${variable} is not the function's usage:\n${configureOutput}")
        endif()
    endforeach()
    return()
endif()

if (CHECK STREQUAL "rewrite")
    # The material is changed in a copy of the shaders, so the repository's own are left alone.
    file(COPY "${SOURCE_ROOT}/ngen_renderer/tests/shaders/" DESTINATION "${WORK_DIR}/shaders")
    set(testShaders "${WORK_DIR}/shaders")
    set(PROJECT_ARGUMENTS -DNGEN_ROOT=${SOURCE_ROOT} -DTEST_SHADERS=${testShaders} -DSLANGC_EXECUTABLE=${SLANGC})
endif()
set(PROJECT_ARGUMENTS -DNGEN_ROOT=${SOURCE_ROOT} -DTEST_SHADERS=${testShaders} -DSLANGC_EXECUTABLE=${SLANGC})
configureProject()
if (NOT configureResult EQUAL 0)
    message(FATAL_ERROR "Configuring the test project failed:\n${configureOutput}")
endif()

if (CHECK STREQUAL "matches")
    expectBuilt(textured_matches)
    expectBuilt(pair_matches)
    expectBuilt(texture_only_matches)
    # The header is written beside the SPIR-V's rule, and says what the reflection gave.
    file(READ "${WORK_DIR}/build/layouts/textured.h" header)
    foreach (expected IN ITEMS
             "namespace textured_layout"
             "kParameterSize = 16;"
             "MaterialField tint{0, 16};"
             "MaterialResource baseTexture{1, ngen::rhi::BindingKind::SampledTexture};"
             "MaterialResource baseSampler{2, ngen::rhi::BindingKind::Sampler};"
             "MaterialResource maskTexture{3, ngen::rhi::BindingKind::SampledTexture};"
             "MaterialResource maskSampler{4, ngen::rhi::BindingKind::Sampler};")
        string(FIND "${header}" "${expected}" position)
        if (position EQUAL -1)
            message(FATAL_ERROR "The header does not hold '${expected}':\n${header}")
        endif()
    endforeach()
elseif (CHECK STREQUAL "rewrite")
    expectBuilt(textured)
    file(READ "${WORK_DIR}/build/layouts/textured.h" before)
    if (NOT before MATCHES "kParameterSize = 16;" OR before MATCHES "extra")
        message(FATAL_ERROR "The first header is not unlit_textured's layout:\n${before}")
    endif()
    # A second value in the block changes the layout and the SPIR-V; the header follows.
    set(material "${testShaders}/materials/unlit_textured.slang")
    file(READ "${material}" source)
    string(REPLACE "    float4 tint;\n" "    float4 tint;\n    float4 extra;\n" source "${source}")
    file(WRITE "${material}" "${source}")
    expectBuilt(textured)
    file(READ "${WORK_DIR}/build/layouts/textured.h" after)
    foreach (expected IN ITEMS "kParameterSize = 32;" "MaterialField extra{16, 16};" "MaterialResource maskSampler{4,")
        string(FIND "${after}" "${expected}" position)
        if (position EQUAL -1)
            message(FATAL_ERROR "The header was not written again with '${expected}':\n${after}")
        endif()
    endforeach()
elseif (CHECK STREQUAL "mismatches")
    expectFailure(pair_swapped "NGEN_CHECK_MATERIAL_FIELD: Parameters::albedo differs from pair_layout::fields::albedo")
    expectFailure(textured_extra_field "NGEN_CHECK_MATERIAL_SIZE: sizeof\\(Parameters\\) differs from textured_layout")
    expectFailure(textured_wrong_index "baseTexture and baseSampler in textured_layout are not texture 1")
    expectFailure(textured_unknown_field "glow")
    expectFailure(textured_unknown_texture "glowTexture")
elseif (CHECK STREQUAL "unsupported")
    expectFailure(bad_buffer "bad_buffer\\.spv: 'items' is a structuredBuffer resource")
    expectFailure(bad_array "bad_array\\.spv: 'textures' is an array of resources")
    expectFailure(bad_texture_array "bad_texture_array\\.spv: 'layers' is a texture2D array resource")
    expectFailure(bad_struct "bad_struct\\.spv: 'inner' is a struct holding resources")
    foreach (name IN ITEMS bad_buffer bad_array bad_texture_array bad_struct)
        if (EXISTS "${WORK_DIR}/build/${name}.spv")
            message(FATAL_ERROR "Building ${name} failed but left ${name}.spv")
        endif()
    endforeach()
else()
    message(FATAL_ERROR "Unknown CHECK '${CHECK}'")
endif()
