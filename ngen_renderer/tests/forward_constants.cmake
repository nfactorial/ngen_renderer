# Spec: material. Behaviour changes go through it.
# Fails unless each linked material's SPIR-V declares exactly the forward shader's three specialization constants, by id,
# name, type and default: alphaTest (0, uint, 0), alphaCutoff (1, float, 0.5) and alphaFades (2, bool, false). Needs
# SPIRV_DIS and SPIRVS (a list of .spv files).
foreach (spirv IN LISTS SPIRVS)
    execute_process(COMMAND ${SPIRV_DIS} ${spirv} OUTPUT_VARIABLE disassembly RESULT_VARIABLE result)
    if (NOT result EQUAL 0)
        message(FATAL_ERROR "spirv-dis failed on ${spirv}")
    endif()

    string(REGEX MATCHALL "OpDecorate %[A-Za-z0-9_]+ SpecId [0-9]+" ids "${disassembly}")
    list(SORT ids)
    set(expectedIds "OpDecorate %alphaCutoff SpecId 1" "OpDecorate %alphaFades SpecId 2" "OpDecorate %alphaTest SpecId 0")
    if (NOT ids STREQUAL expectedIds)
        message(FATAL_ERROR "${spirv}: expected alphaTest, alphaCutoff and alphaFades at ids 0, 1 and 2, found: ${ids}")
    endif()

    foreach (declaration IN ITEMS "%alphaTest = OpSpecConstant %uint 0" "%alphaCutoff = OpSpecConstant %float 0.5"
                                  "%alphaFades = OpSpecConstantFalse %bool")
        string(FIND "${disassembly}" "${declaration}\n" position)
        if (position EQUAL -1)
            message(FATAL_ERROR "${spirv}: '${declaration}' is not declared")
        endif()
    endforeach()
endforeach()
