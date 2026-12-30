# Spec: build. Behaviour changes go through it.
# Configures ngen's root with NGEN_BUILD_GRAPHICS off, where neither Vulkan nor SDL3 can be found: it stops for neither,
# and fetches no package.
# Run with: cmake -DNGEN_ROOT_DIRECTORY=<ngen> -DWORK_DIR=<dir> and child_project_arguments.cmake's
#           -P without_graphics.cmake
file(REMOVE_RECURSE "${WORK_DIR}")

include("${CHILD_PROJECT_SCRIPT}")
unset(ENV{VULKAN_SDK})
set(PROJECT_DIRECTORY "${NGEN_ROOT_DIRECTORY}")
set(PROJECT_ARGUMENTS
    -DNGEN_BUILD_GRAPHICS=OFF
    -DCMAKE_DISABLE_FIND_PACKAGE_Vulkan=ON
    -DCMAKE_DISABLE_FIND_PACKAGE_SDL3=ON)

expectConfigured()
expectNotFetched(sdl3)
expectNotFetched(vulkanmemoryallocator)
expectNotFetched(googletest)
