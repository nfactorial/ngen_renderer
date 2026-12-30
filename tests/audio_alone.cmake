# Spec: build. Behaviour changes go through it.
# Configures audio_alone, a project that adds only the audio module, where neither Vulkan nor SDL3 can be found, and
# builds its program, which links ngen::audio.
# Run with: cmake -DNGEN_AUDIO_DIRECTORY=<audio> -DWORK_DIR=<dir> -DMINIAUDIO_SOURCE_DIR=<dir>
#           and child_project_arguments.cmake's -P audio_alone.cmake
file(REMOVE_RECURSE "${WORK_DIR}")

include("${CHILD_PROJECT_SCRIPT}")
unset(ENV{VULKAN_SDK})
set(PROJECT_DIRECTORY "${CMAKE_CURRENT_LIST_DIR}/audio_alone")
set(PROJECT_ARGUMENTS
    -DNGEN_AUDIO_DIRECTORY=${NGEN_AUDIO_DIRECTORY}
    -DCMAKE_DISABLE_FIND_PACKAGE_Vulkan=ON
    -DCMAKE_DISABLE_FIND_PACKAGE_SDL3=ON
    -DFETCHCONTENT_SOURCE_DIR_MINIAUDIO=${MINIAUDIO_SOURCE_DIR})

expectConfigured()
expectNotFetched(sdl3)
expectNotFetched(vulkanmemoryallocator)
expectNotFetched(googletest)
expectBuilt(game)
