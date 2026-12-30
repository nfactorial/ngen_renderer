# Spec: build. Behaviour changes go through it.
cmake_minimum_required(VERSION 3.24)

# Already in the build: a game, the root or another module added it first.
if (TARGET ngen_audio)
    return()
endif()

project(ngen_audio LANGUAGES CXX)

option(NGEN_BUILD_TESTS     "Build the unit tests." ${PROJECT_IS_TOP_LEVEL})
option(NGEN_BUILD_EXAMPLES  "Build the examples." ${PROJECT_IS_TOP_LEVEL})

include(../cmake/module.cmake)
ngen_add_needed_module(../core)
include(cmake/dependencies.cmake)

if (NGEN_BUILD_TESTS)
    enable_testing()
    include(../cmake/fetch_googletest.cmake)
endif()

add_library(ngen_audio STATIC
    source/bank/bank_store.cpp
    source/bank/sound_decoder.cpp
    source/bank/sound_stream.cpp
    source/device/audio_device.cpp
    source/device/device_impl.cpp
    source/device/miniaudio_backend.cpp
    source/miniaudio_impl.cpp
    source/mixer/mixer.cpp
    source/mixer/stream_buffer.cpp
    source/worker/worker.cpp
)
add_library(ngen::audio ALIAS ngen_audio)

target_include_directories(ngen_audio
    PUBLIC include
    PRIVATE source
)
# miniaudio is an implementation detail: its headers stay off the public include path.
target_include_directories(ngen_audio SYSTEM PRIVATE ${miniaudio_SOURCE_DIR})
target_link_libraries(ngen_audio PUBLIC ngen::core)

if (NGEN_BUILD_EXAMPLES)
    add_executable(first_sounds examples/first_sounds/main.cpp)
    target_link_libraries(first_sounds PRIVATE ngen::audio)

    if (NGEN_BUILD_TESTS)
        add_test(NAME FirstSounds.NoArgumentsPrintsUsage
            COMMAND ${CMAKE_COMMAND} -DEXE=$<TARGET_FILE:first_sounds> -DEXPECT=usage:
                -P ${CMAKE_CURRENT_SOURCE_DIR}/tests/examples/first_sounds_cli.cmake)
        add_test(NAME FirstSounds.MissingFileNamesIt
            COMMAND ${CMAKE_COMMAND} -DEXE=$<TARGET_FILE:first_sounds> "-DARGS=no_such_music.ogg;no_such_effect.wav"
                -DEXPECT=no_such_music.ogg -P ${CMAKE_CURRENT_SOURCE_DIR}/tests/examples/first_sounds_cli.cmake)
    endif()
endif()

if (NGEN_BUILD_TESTS)
    add_subdirectory(tests)
endif()
