# Spec: material-build. Behaviour changes go through it.
# Checks that ngen_compile_slang_module called without OUTPUT, or with an extra argument, stops configure with its usage.
# Run with: cmake -DSOURCE_ROOT=<ngen> -DWORK_DIR=<dir> -DSLANGC=<slangc> -P module_usage.cmake
file(REMOVE_RECURSE "${WORK_DIR}")

foreach (case IN ITEMS no_output extra_argument)
    execute_process(
        COMMAND "${CMAKE_COMMAND}" -S "${SOURCE_ROOT}/ngen_renderer/tests/module_usage" -B "${WORK_DIR}/${case}"
                -DNGEN_SOURCE_ROOT=${SOURCE_ROOT} -DSLANGC_EXECUTABLE=${SLANGC} -DCASE=${case}
        RESULT_VARIABLE result
        OUTPUT_VARIABLE output
        ERROR_VARIABLE output
    )
    if (result EQUAL 0)
        message(FATAL_ERROR "Configuring with '${case}' succeeded; it must fail:\n${output}")
    endif()
    # CMake wraps the message's lines, so compare with the whitespace collapsed.
    string(REGEX REPLACE "[ \n]+" " " flat "${output}")
    if (NOT flat MATCHES "ngen_compile_slang_module\\(<source\\.slang> OUTPUT <file\\.slang-module> \\[IMPORT_PATH <dir>\\.\\.\\.\\]\\)")
        message(FATAL_ERROR "Configuring with '${case}' failed without the usage line:\n${output}")
    endif()
endforeach()
