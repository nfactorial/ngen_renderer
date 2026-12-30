# Spec: build. Behaviour changes go through it.
# The package only audio needs, fetched at configure time so a clone builds with no other step.

include(FetchContent)

# miniaudio: the output device, and the decoders for the sound bank. Only its sources are wanted, so its own CMake project
# (examples, tests) is skipped by pointing SOURCE_SUBDIR at a directory that has none. Its extras/
# folder carries stb_vorbis, which miniaudio uses to decode Ogg Vorbis.
FetchContent_Declare(miniaudio
    GIT_REPOSITORY https://github.com/mackron/miniaudio.git
    GIT_TAG        0.11.26
    GIT_SHALLOW    TRUE
    SOURCE_SUBDIR  no_cmake_project
)
FetchContent_MakeAvailable(miniaudio)
