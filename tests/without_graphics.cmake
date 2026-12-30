# Spec: build. Behaviour changes go through it.
# Configures ngen's root with NGEN_BUILD_GRAPHICS off, where neither Vulkan nor SDL3 can be found: it stops for neither
# and fetches neither, and still has core. With WITH_TESTS off it fetches no package at all; with it on, core's tests
# build and pass.
# Run with: cmake -DNGEN_ROOT_DIRECTORY=<ngen> -DWITH_TESTS=<bool> -DWORK_DIR=<dir> [-DGOOGLETEST_SOURCE_DIR=<dir>]
#           and child_project_arguments.cmake's -P without_graphics.cmake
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

expectConfigured()
expectNotFetched(sdl3)
expectNotFetched(vulkanmemoryallocator)
if (NOT WITH_TESTS)
    expectNotFetched(googletest)
    expectBuilt(ngen_core)
    return()
endif()

expectBuilt(ngen_core_tests)
expectTestsPass("Core's")
