# Spec: build. Behaviour changes go through it.
# Configures added_modules, a game that adds the root or modules named by ADDED, and checks which targets it has:
# - With WITH_TESTS off the game sets none of ngen's options, unless audio is turned off: each library once, no test or
#   example, and no GoogleTest. Without audio it also has no miniaudio.
# - With WITH_TESTS on it asks for tests and examples: those of the module it adds, and none of a module that one needs.
# WITH_AUDIO is the root's NGEN_BUILD_AUDIO; MINIAUDIO_SOURCE_DIR is read only by a game that gets the audio module.
# Run with: cmake -DADDED=<names, separated by commas> -DWITH_TESTS=<bool> -DWITH_AUDIO=<bool> -DNGEN_ROOT_DIRECTORY=<ngen>
#           -DNGEN_CORE_DIRECTORY=<core> -DNGEN_PLATFORM_DIRECTORY=<platform> -DNGEN_GRAPHICS_DIRECTORY=<graphics>
#           -DNGEN_AUDIO_DIRECTORY=<audio> -DWORK_DIR=<dir> -DVMA_SOURCE_DIR=<dir> -DGOOGLETEST_SOURCE_DIR=<dir>
#           -DMINIAUDIO_SOURCE_DIR=<dir> -DSLANGC=<slangc> and child_project_arguments.cmake's -P added_modules.cmake
file(REMOVE_RECURSE "${WORK_DIR}")

include("${CHILD_PROJECT_SCRIPT}")
string(REPLACE "," ";" added "${ADDED}")
set(hasAudio OFF)
if ("audio" IN_LIST added OR ("root" IN_LIST added AND WITH_AUDIO))
    set(hasAudio ON)
endif()
set(PROJECT_DIRECTORY "${CMAKE_CURRENT_LIST_DIR}/added_modules")
set(PROJECT_ARGUMENTS
    -DADDED=${ADDED}
    -DNGEN_ROOT_DIRECTORY=${NGEN_ROOT_DIRECTORY}
    -DNGEN_CORE_DIRECTORY=${NGEN_CORE_DIRECTORY}
    -DNGEN_PLATFORM_DIRECTORY=${NGEN_PLATFORM_DIRECTORY}
    -DNGEN_GRAPHICS_DIRECTORY=${NGEN_GRAPHICS_DIRECTORY}
    -DNGEN_AUDIO_DIRECTORY=${NGEN_AUDIO_DIRECTORY}
    -DSDL3_DIR=${SDL3_STUB_DIRECTORY}
    -DFETCHCONTENT_SOURCE_DIR_VULKANMEMORYALLOCATOR=${VMA_SOURCE_DIR}
    -DSLANGC_EXECUTABLE=${SLANGC})
if (NOT WITH_AUDIO)
    list(APPEND PROJECT_ARGUMENTS -DNGEN_BUILD_AUDIO=OFF)
endif()
# Given only to a game that should get audio, so that any other that added it would fetch miniaudio, which is checked.
if (hasAudio)
    list(APPEND PROJECT_ARGUMENTS -DFETCHCONTENT_SOURCE_DIR_MINIAUDIO=${MINIAUDIO_SOURCE_DIR})
endif()
if (WITH_TESTS)
    list(APPEND PROJECT_ARGUMENTS -DNGEN_BUILD_TESTS=ON -DNGEN_BUILD_EXAMPLES=ON
         -DFETCHCONTENT_SOURCE_DIR_GOOGLETEST=${GOOGLETEST_SOURCE_DIR})
endif()

# CMake's file API lists the targets of the configured project, whatever folder each is in.
set(api "${WORK_DIR}/build/.cmake/api/v1")
file(WRITE "${api}/query/codemodel-v2" "")
expectConfigured()
file(GLOB reply "${api}/reply/codemodel-v2-*.json")
file(READ "${reply}" codemodel)
string(JSON count LENGTH "${codemodel}" configurations 0 targets)
math(EXPR last "${count} - 1")
set(targets)
foreach (index RANGE ${last})
    string(JSON name GET "${codemodel}" configurations 0 targets ${index} name)
    # The generator's own, and the package's that every game has.
    if (NOT name MATCHES "^(ALL_BUILD|ZERO_CHECK|RUN_TESTS|VulkanMemoryAllocator)$")
        list(APPEND targets ${name})
    endif()
endforeach()
list(SORT targets)

if (WITH_TESTS)
    if (ADDED STREQUAL "audio")
        set(asked ngen_audio_tests ngen_audio_device_tests first_sounds)
    else()
        set(asked ngen_rhi_tests ngen_renderer_tests example_mesh)
    endif()
    foreach (expected IN LISTS asked)
        if (NOT expected IN_LIST targets)
            message(FATAL_ERROR "The game asked for tests and examples and has no ${expected}: ${targets}")
        endif()
    endforeach()
    foreach (unexpected IN ITEMS ngen_core_tests ngen_platform_tests)
        if (unexpected IN_LIST targets)
            message(FATAL_ERROR "The game has the tests of a module it did not add: ${targets}")
        endif()
    endforeach()
    return()
endif()

set(expected ngen_core)
if (ADDED MATCHES "root|platform|graphics")
    list(APPEND expected ngen_platform ngen_platform_sdl)
endif()
if (ADDED MATCHES "root|graphics")
    list(APPEND expected ngen_material_reload ngen_renderer ngen_rhi ngen_rhi_vulkan ngen_shared_slang_modules)
endif()
if (hasAudio)
    list(APPEND expected ngen_audio)
endif()
list(SORT expected)
if (NOT targets STREQUAL expected)
    message(FATAL_ERROR "With '${ADDED}' added the game has the targets '${targets}', not '${expected}'")
endif()
expectNotFetched(googletest)
if (NOT hasAudio)
    expectNotFetched(miniaudio)
endif()
