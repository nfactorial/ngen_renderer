# Spec: build. Behaviour changes go through it.
# Configures graphics_alone, a project that adds only the graphics module, with SDL3 as an installed package, and builds
# the program in its own folder, which links the SDL window and the Vulkan backend: the targets of the packages those
# link are visible there.
# Run with: cmake -DNGEN_GRAPHICS_DIRECTORY=<graphics> -DWORK_DIR=<dir> -DSDL3_PACKAGE=<folder of SDL3Config.cmake>
#           -DVMA_SOURCE_DIR=<dir> -DSLANGC=<slangc> and child_project_arguments.cmake's -P graphics_alone.cmake
file(REMOVE_RECURSE "${WORK_DIR}")

include("${CHILD_PROJECT_SCRIPT}")
set(PROJECT_DIRECTORY "${CMAKE_CURRENT_LIST_DIR}/graphics_alone")
set(PROJECT_ARGUMENTS
    -DNGEN_GRAPHICS_DIRECTORY=${NGEN_GRAPHICS_DIRECTORY}
    -DSDL3_DIR=${SDL3_PACKAGE}
    -DFETCHCONTENT_SOURCE_DIR_VULKANMEMORYALLOCATOR=${VMA_SOURCE_DIR}
    -DSLANGC_EXECUTABLE=${SLANGC})

expectConfigured()
expectNotFetched(sdl3)
expectNotFetched(miniaudio)
expectBuilt(game)
