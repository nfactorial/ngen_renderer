# Runs EXAMPLE, with ARGUMENTS (one string, split at its spaces) when given, from a folder holding none of its compiled files but PRESENT_FILE, and checks
# that it names EXPECTED on stderr, prints nothing to stdout and exits with status 1. MISSING_FILE (shaders/<name>.spv),
# the file the folder lacks, is what is expected when EXPECTED is not given. PRESENT_FILE, when given, is a compiled
# file the example loads too, copied into the folder's shaders/.
file(REMOVE_RECURSE "${WORK_DIR}")
file(MAKE_DIRECTORY "${WORK_DIR}")
if (DEFINED PRESENT_FILE)
    file(COPY "${PRESENT_FILE}" DESTINATION "${WORK_DIR}/shaders")
endif()
if (NOT DEFINED EXPECTED)
    set(EXPECTED "${MISSING_FILE}")
endif()

separate_arguments(arguments UNIX_COMMAND "${ARGUMENTS}")

execute_process(
    COMMAND "${EXAMPLE}" ${arguments}
    WORKING_DIRECTORY "${WORK_DIR}"
    RESULT_VARIABLE exit_code
    OUTPUT_VARIABLE out
    ERROR_VARIABLE err
)

if (NOT exit_code EQUAL 1)
    message(FATAL_ERROR "Expected exit status 1, got '${exit_code}'.")
endif()
string(REPLACE "." "\\." expected_pattern "${EXPECTED}")
if (NOT err MATCHES "${expected_pattern}")
    message(FATAL_ERROR "stderr does not name ${EXPECTED}: '${err}'")
endif()
if (NOT out STREQUAL "")
    message(FATAL_ERROR "Expected nothing on stdout, got: '${out}'")
endif()
