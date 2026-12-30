# Spec: material. Behaviour changes go through it.
# Fails unless the probe SPIR-V (shaders/probe/model_constants.slang linked with one model) holds the constants that
# model declares: 7000 + kId, and 8001 or 8000 for kDeferrable true or false, and not the other deferrable value.
# Needs SPIRV_DIS, SPIRV, ID and DEFERRABLE (true or false).
execute_process(COMMAND ${SPIRV_DIS} ${SPIRV} OUTPUT_VARIABLE disassembly RESULT_VARIABLE result)
if (NOT result EQUAL 0)
    message(FATAL_ERROR "spirv-dis failed on ${SPIRV}")
endif()

math(EXPR idConstant "7000 + ${ID}")
if (DEFERRABLE STREQUAL "true")
    set(expectedDeferrable 8001)
    set(otherDeferrable 8000)
else()
    set(expectedDeferrable 8000)
    set(otherDeferrable 8001)
endif()

# A constant is declared as `%x = OpConstant %uint <value>`; every kId is another constant, so only the expected one may
# be present among 7000 to 7015.
foreach (id RANGE 0 15)
    math(EXPR value "7000 + ${id}")
    set(present OFF)
    if (disassembly MATCHES "OpConstant %uint ${value}\n")
        set(present ON)
    endif()
    if (value EQUAL idConstant AND NOT present)
        message(FATAL_ERROR "${SPIRV}: kId ${ID} (constant ${value}) is not written")
    elseif (NOT value EQUAL idConstant AND present)
        message(FATAL_ERROR "${SPIRV}: kId is not ${ID}: found constant ${value}")
    endif()
endforeach()
if (NOT disassembly MATCHES "OpConstant %uint ${expectedDeferrable}\n")
    message(FATAL_ERROR "${SPIRV}: kDeferrable ${DEFERRABLE} (constant ${expectedDeferrable}) is not written")
endif()
if (disassembly MATCHES "OpConstant %uint ${otherDeferrable}\n")
    message(FATAL_ERROR "${SPIRV}: kDeferrable is not ${DEFERRABLE}: found constant ${otherDeferrable}")
endif()
