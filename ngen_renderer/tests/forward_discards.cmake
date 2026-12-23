# Spec: material. Behaviour changes go through it.
# Fails unless a linked Standard material's fragment shader takes the alpha's fwidth before any discard, and discards
# before it lights the pixel, which its first read of the light pool marks. slangc writes the blocks of a selection after
# the block that starts it and before the one it ends at, so the order written is the order run. Needs SPIRV_DIS and
# SPIRV.
execute_process(COMMAND ${SPIRV_DIS} ${SPIRV} OUTPUT_VARIABLE disassembly RESULT_VARIABLE result)
if (NOT result EQUAL 0)
    message(FATAL_ERROR "spirv-dis failed on ${SPIRV}")
endif()
string(FIND "${disassembly}" "%fragmentMain = OpFunction" start)
string(SUBSTRING "${disassembly}" ${start} -1 fragment)

string(FIND "${fragment}" "OpFwidth" derivative)
string(REGEX MATCHALL "OpKill|OpDemoteToHelperInvocation" discards "${fragment}")
list(LENGTH discards discardCount)
string(FIND "${fragment}" "OpKill" firstDiscard)
string(FIND "${fragment}" "OpKill" lastDiscard REVERSE)
string(FIND "${fragment}" "%lightPool" lighting)
if (NOT discards STREQUAL "OpKill;OpKill" OR derivative EQUAL -1 OR lighting EQUAL -1)
    message(FATAL_ERROR "${SPIRV}: expected an fwidth, two OpKills and a read of the light pool, found fwidth at "
                        "${derivative}, ${discardCount} discards (${discards}) and the light pool at ${lighting}")
endif()
if (NOT derivative LESS firstDiscard)
    message(FATAL_ERROR "${SPIRV}: a discard comes before the fwidth")
endif()
if (NOT lastDiscard LESS lighting)
    message(FATAL_ERROR "${SPIRV}: the pixel is lit before a discard")
endif()
