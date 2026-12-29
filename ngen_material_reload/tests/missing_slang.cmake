# Spec: material-reload. Behaviour changes go through it.
# With NGEN_BUILD_MATERIAL_RELOAD on, cmake/material_reload.cmake stops configure when the Vulkan SDK has no slang.h or
# no slang library, with a message naming the option and what is missing.
# Run with: cmake -DSOURCE_ROOT=<ngen> -DWORK_DIR=<dir> -P missing_slang.cmake
file(REMOVE_RECURSE "${WORK_DIR}")

# Includes the script with an SDK that holds only `files`, which must stop it with an error that names the option and
# matches `pattern`, and does not match `otherPattern`.
function(expectStop sdk files pattern otherPattern)
    file(MAKE_DIRECTORY "${WORK_DIR}/${sdk}")
    foreach (name IN LISTS files)
        file(WRITE "${WORK_DIR}/${sdk}/${name}" "")
    endforeach()
    # The affixes are those a project's platform gives, which a script has none of.
    execute_process(
        COMMAND "${CMAKE_COMMAND}" -E env "VULKAN_SDK=${WORK_DIR}/${sdk}"
                "${CMAKE_COMMAND}" -DNGEN_BUILD_MATERIAL_RELOAD=ON -DCMAKE_FIND_LIBRARY_PREFIXES=lib
                -DCMAKE_FIND_LIBRARY_SUFFIXES=.a -P "${SOURCE_ROOT}/cmake/material_reload.cmake"
        RESULT_VARIABLE result
        OUTPUT_VARIABLE output
        ERROR_VARIABLE output
    )
    # CMake wraps a message's lines, so compare with the whitespace collapsed.
    string(REGEX REPLACE "[ \n]+" " " output "${output}")
    if (result EQUAL 0)
        message(FATAL_ERROR "With ${sdk} the script did not stop:\n${output}")
    endif()
    if (NOT output MATCHES "NGEN_BUILD_MATERIAL_RELOAD is ON" OR NOT output MATCHES "${pattern}")
        message(FATAL_ERROR "With ${sdk} the error does not name the option and match '${pattern}':\n${output}")
    endif()
    if (otherPattern AND output MATCHES "${otherPattern}")
        message(FATAL_ERROR "With ${sdk} the error matches '${otherPattern}', which is not missing:\n${output}")
    endif()
endfunction()

expectStop(neither "" "slang\\.h.*slang library" "")
expectStop(header_only "include/slang/slang.h" "slang library" "slang\\.h")
expectStop(library_only "lib/libslang.a" "slang\\.h" "slang library")
