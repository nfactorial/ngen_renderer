# Spec: audio-example. Runs first_sounds (EXE) with ARGS (a ;-list) and checks it exits non-zero with
# EXPECT in its stderr.
execute_process(COMMAND ${EXE} ${ARGS} RESULT_VARIABLE result ERROR_VARIABLE err OUTPUT_QUIET)
if (result EQUAL 0)
    message(FATAL_ERROR "first_sounds exited 0, expected non-zero")
endif()
if (NOT err MATCHES "${EXPECT}")
    message(FATAL_ERROR "stderr does not match '${EXPECT}': ${err}")
endif()
