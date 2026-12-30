# Spec: material-reload. Behaviour changes go through it.
# Configures use_reload, a project that adds ngen with add_subdirectory and calls ngen_use_material_reload alone, and
# builds and runs its programs: in Debug and RelWithDebInfo each has NGEN_MATERIAL_RELOAD defined, calls
# enableMaterialReload and, on Windows, has Slang's three libraries beside it; in Release and MinSizeRel, and in every
# configuration once NGEN_BUILD_MATERIAL_RELOAD is off, it has none of this. A generator of several configurations gives
# all four from one configure.
# Run with: cmake -DNGEN_SOURCE_DIR=<ngen> -DCHILD_PROJECT_SCRIPT=<child_project.cmake> -DSDL3_STUB_DIRECTORY=<dir>
#           -DWORK_DIR=<dir> -DVMA_SOURCE_DIR=<dir> -DSLANGC=<slangc> -DMULTI_CONFIG=<bool> and child_project.cmake's
#           variables but for CONFIG -P use_reload.cmake
file(REMOVE_RECURSE "${WORK_DIR}")

include("${CHILD_PROJECT_SCRIPT}")
set(PROJECT_DIRECTORY "${CMAKE_CURRENT_LIST_DIR}/use_reload")
set(PROJECT_ARGUMENTS
    -DNGEN_SOURCE_DIR=${NGEN_SOURCE_DIR}
    -DNGEN_BUILD_TESTS=OFF -DNGEN_BUILD_EXAMPLES=OFF
    -DSDL3_DIR=${SDL3_STUB_DIRECTORY}
    -DFETCHCONTENT_SOURCE_DIR_VULKANMEMORYALLOCATOR=${VMA_SOURCE_DIR}
    -DSLANGC_EXECUTABLE=${SLANGC})

macro(expectConfigured)
    configureProject(${ARGN})
    if (NOT configureResult EQUAL 0)
        message(FATAL_ERROR "The project was not configured:\n${configureOutput}")
    endif()
endmacro()

# Builds every target in that configuration. The two programs then print `state`, and Slang's libraries are beside each
# target but the static library exactly when that is `reloading`.
function(expectState config state)
    set(childBuildArguments --config ${config})
    expectBuilt(everything)
    set(folder "${WORK_DIR}/build/out")
    foreach (program IN ITEMS game split_game)
        execute_process(COMMAND "${folder}/${program}/${config}/${program}"
                        RESULT_VARIABLE result OUTPUT_VARIABLE output ERROR_VARIABLE output
                        OUTPUT_STRIP_TRAILING_WHITESPACE)
        if (NOT result EQUAL 0 OR NOT output STREQUAL state)
            message(FATAL_ERROR "In ${config}, ${program} gave ${result} and printed '${output}', not '${state}'")
        endif()
    endforeach()
    if (NOT CMAKE_HOST_WIN32)
        return()
    endif()
    foreach (target IN ITEMS game split_game shared_gameplay plugin gameplay)
        if (NOT EXISTS "${folder}/${target}/${config}")
            message(FATAL_ERROR "${target} was not built in ${config}")
        endif()
        file(GLOB copied RELATIVE "${folder}/${target}/${config}" "${folder}/${target}/${config}/slang*.dll")
        list(SORT copied)
        if (state STREQUAL "reloading" AND NOT target STREQUAL "gameplay")
            set(expected slang-compiler.dll slang-glslang.dll slang.dll)
        else()
            set(expected "")
        endif()
        if (NOT "${copied}" STREQUAL "${expected}")
            message(FATAL_ERROR "In ${config}, beside ${target} are '${copied}' of Slang's libraries, not '${expected}'")
        endif()
    endforeach()
endfunction()

set(root "${WORK_DIR}")
if (MULTI_CONFIG)
    expectConfigured()
endif()
foreach (entry IN ITEMS "Release|not reloading" "MinSizeRel|not reloading" "RelWithDebInfo|reloading" "Debug|reloading")
    string(REPLACE "|" ";" entry "${entry}")
    list(GET entry 0 config)
    list(GET entry 1 state)
    if (NOT MULTI_CONFIG)
        set(WORK_DIR "${root}/${config}")
        expectConfigured(-DCMAKE_BUILD_TYPE=${config})
    endif()
    expectState(${config} ${state})
endforeach()

# The last tree again, whose programs were reloading, without the library. What was built goes first, so that no copy of
# Slang's libraries is left over.
file(REMOVE_RECURSE "${WORK_DIR}/build/out")
expectConfigured(-DNGEN_BUILD_MATERIAL_RELOAD=OFF)
expectState(Debug "not reloading")
