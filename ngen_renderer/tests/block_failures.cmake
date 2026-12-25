# Spec: material-build. Behaviour changes go through it.
# Included by material_build.cmake and material_layout.cmake, whose projects build the same materials without and with a
# layout header: each material's block holds something ngen cannot bind, so its build must fail naming the field.

# name|field|problem
set(blockFailures
    "bad_block_rw_buffer|items|is a readWrite structuredBuffer resource, which shaders can write"
    "bad_block_rw_texture|image|is a readWrite texture2D resource, which shaders can write"
    "bad_block_unbounded|textures|is an unbounded array"
    "bad_block_array_of_arrays|grid|is an array of arrays"
    "bad_block_struct|inner|is a struct holding resources"
    "bad_block_mixed_struct|inners|is a struct holding resources"
    "bad_block_multisample|samples|is a texture2D multisample"
    "bad_block_constant_buffer|constants|is a constantBuffer"
    "bad_block_not_a_struct|parameters|is a readWrite structuredBuffer resource, which shaders can write")
set(blockAllows "values, textures, samplers, read-only buffers and fixed-size arrays of these")

# Builds each, expecting its message and no SPIR-V (expectFailure, with EXPECT_SPIRV set or not).
function(expectBlockFailures)
    foreach (entry IN LISTS blockFailures)
        string(REPLACE "|" ";" entry "${entry}")
        list(GET entry 0 name)
        list(GET entry 1 field)
        list(GET entry 2 problem)
        expectFailure(${name} "ngen_compile_material: ${name}\\.spv: '${field}' ${problem}; a material's block holds ${blockAllows}")
        if (EXISTS "${WORK_DIR}/build/${name}.spv")
            message(FATAL_ERROR "Building ${name} failed but left ${name}.spv")
        endif()
    endforeach()
endfunction()
