# Spec: build. Behaviour changes go through it.
# A game that adds only the audio module, from audio_alone.cmake.
cmake_minimum_required(VERSION 3.24)
project(ngen_audio_alone_test LANGUAGES CXX)

add_subdirectory(${NGEN_AUDIO_DIRECTORY} ngen/audio)

add_executable(game main.cpp)
target_link_libraries(game PRIVATE ngen::audio)
