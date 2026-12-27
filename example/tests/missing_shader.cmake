# Runs EXAMPLE from a folder with no MISSING_FILE (shaders/<name>.spv) and checks it names the file on stderr,
# prints nothing to stdout and exits with status 1. PRESENT_FILE, when given, is a compiled file the example loads too,
# copied into the folder's shaders/.
file(REMOVE_RECURSE "${WORK_DIR}")
file(MAKE_DIRECTORY "${WORK_DIR}")
if (DEFINED PRESENT_FILE)
    file(COPY "${PRESENT_FILE}" DESTINATION "${WORK_DIR}/shaders")
endif()

execute_process(
    COMMAND "${EXAMPLE}"
    WORKING_DIRECTORY "${WORK_DIR}"
    RESULT_VARIABLE exit_code
    OUTPUT_VARIABLE out
    ERROR_VARIABLE err
)

if (NOT exit_code EQUAL 1)
    message(FATAL_ERROR "Expected exit status 1, got '${exit_code}'.")
endif()
string(REPLACE "." "\\." missing_pattern "${MISSING_FILE}")
if (NOT err MATCHES "${missing_pattern}")
    message(FATAL_ERROR "stderr does not name ${MISSING_FILE}: '${err}'")
endif()
if (NOT out STREQUAL "")
    message(FATAL_ERROR "Expected nothing on stdout, got: '${out}'")
endif()
