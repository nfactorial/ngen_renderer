# Spec: build. Behaviour changes go through it.
# A game that adds what ADDED names (root, core, platform, graphics, audio), separated by commas and in that order, from
# added_modules.cmake.
cmake_minimum_required(VERSION 3.24)
project(ngen_added_modules_test LANGUAGES CXX)

# Each is given the build folder it has by default when ngen is a folder of the game's.
string(REPLACE "," ";" added "${ADDED}")
foreach (name IN LISTS added)
    if (name STREQUAL "root")
        add_subdirectory(${NGEN_ROOT_DIRECTORY} ngen)
    elseif (name STREQUAL "core")
        add_subdirectory(${NGEN_CORE_DIRECTORY} ngen/core)
    elseif (name STREQUAL "platform")
        add_subdirectory(${NGEN_PLATFORM_DIRECTORY} ngen/platform)
    elseif (name STREQUAL "graphics")
        add_subdirectory(${NGEN_GRAPHICS_DIRECTORY} ngen/graphics)
    elseif (name STREQUAL "audio")
        add_subdirectory(${NGEN_AUDIO_DIRECTORY} ngen/audio)
    else()
        message(FATAL_ERROR "ADDED names '${name}', not root, core, platform, graphics or audio")
    endif()
endforeach()
