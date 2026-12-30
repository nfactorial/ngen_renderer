# Spec: material. Behaviour changes go through it.
# Fails unless each linked material's SPIR-V declares exactly one push-constant block, whose members are `world` at
# offset 0 and `lights` at offset 64 (a 48-byte LightSetData, so 112 bytes in all), and unless `push_constant` appears
# in mesh.slang alone among ngen's material shaders. Needs SPIRV_DIS, SHADER_DIR and SPIRVS (a list of .spv files).
file(GLOB shaders "${SHADER_DIR}/*.slang")
foreach (shader IN LISTS shaders)
    file(READ "${shader}" source)
    cmake_path(GET shader FILENAME name)
    if (source MATCHES "push_constant" AND NOT name STREQUAL "mesh.slang")
        message(FATAL_ERROR "${name} declares a push constant; only mesh.slang may")
    endif()
endforeach()

foreach (spirv IN LISTS SPIRVS)
    execute_process(COMMAND ${SPIRV_DIS} ${spirv} OUTPUT_VARIABLE disassembly RESULT_VARIABLE result)
    if (NOT result EQUAL 0)
        message(FATAL_ERROR "spirv-dis failed on ${spirv}")
    endif()

    string(REGEX MATCHALL "OpVariable %_ptr_PushConstant_[A-Za-z0-9_]+ PushConstant" variables "${disassembly}")
    list(LENGTH variables count)
    if (NOT count EQUAL 1)
        message(FATAL_ERROR "${spirv}: expected one push-constant block, found ${count}: ${variables}")
    endif()
    string(REGEX MATCH "%_ptr_PushConstant_([A-Za-z0-9_]+)" ignored "${variables}")
    set(block ${CMAKE_MATCH_1})

    # The block's members, by index: world (0) then lights (1), and no third.
    string(REGEX MATCHALL "OpMemberDecorate %${block} [0-9]+ Offset [0-9]+" offsets "${disassembly}")
    if (NOT offsets STREQUAL "OpMemberDecorate %${block} 0 Offset 0;OpMemberDecorate %${block} 1 Offset 64")
        message(FATAL_ERROR "${spirv}: expected world at offset 0 and lights at 64 in ${block}, found: ${offsets}")
    endif()
    # lights is a LightSetData: 48 bytes, so the block ends at 112.
    if (NOT disassembly MATCHES "OpTypeStruct %mat4v4float %LightSetData[A-Za-z0-9_]*\n")
        message(FATAL_ERROR "${spirv}: ${block} is not a mat4 then a LightSetData")
    endif()
endforeach()
