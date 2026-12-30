# Spec: build. Behaviour changes go through it.
# Configures ngen's root with NGEN_BUILD_GRAPHICS off, where neither Vulkan nor SDL3 can be found: it stops for neither
# and fetches neither, and still has core. With MINIAUDIO_SOURCE_DIR given, the audio module is on, has that miniaudio,
# and builds. Without it the audio module is off, and then: with WITH_TESTS off the project fetches no package at all;
# with it on, core's tests build and pass.
# Run with: cmake -DNGEN_ROOT_DIRECTORY=<ngen> -DWITH_TESTS=<bool> -DWORK_DIR=<dir> [-DGOOGLETEST_SOURCE_DIR=<dir>]
#           [-DMINIAUDIO_SOURCE_DIR=<dir>] and child_project_arguments.cmake's -P without_graphics.cmake
file(REMOVE_RECURSE "${WORK_DIR}")

include("${CHILD_PROJECT_SCRIPT}")
unset(ENV{VULKAN_SDK})
set(PROJECT_DIRECTORY "${NGEN_ROOT_DIRECTORY}")
set(PROJECT_ARGUMENTS
    -DNGEN_BUILD_GRAPHICS=OFF
    -DNGEN_BUILD_TESTS=${WITH_TESTS}
    -DCMAKE_DISABLE_FIND_PACKAGE_Vulkan=ON
    -DCMAKE_DISABLE_FIND_PACKAGE_SDL3=ON)
if (WITH_TESTS)
    list(APPEND PROJECT_ARGUMENTS -DFETCHCONTENT_SOURCE_DIR_GOOGLETEST=${GOOGLETEST_SOURCE_DIR})
endif()
if (MINIAUDIO_SOURCE_DIR)
    list(APPEND PROJECT_ARGUMENTS -DFETCHCONTENT_SOURCE_DIR_MINIAUDIO=${MINIAUDIO_SOURCE_DIR})
else()
    list(APPEND PROJECT_ARGUMENTS -DNGEN_BUILD_AUDIO=OFF)
endif()

expectConfigured()
expectNotFetched(sdl3)
expectNotFetched(vulkanmemoryallocator)
if (MINIAUDIO_SOURCE_DIR)
    expectNotFetched(googletest)
    expectBuilt(ngen_audio)
    return()
endif()
expectNotFetched(miniaudio)
if (NOT WITH_TESTS)
    expectNotFetched(googletest)
    expectBuilt(ngen_core)
    return()
endif()

expectBuilt(ngen_core_tests)
expectTestsPass("Core's")
