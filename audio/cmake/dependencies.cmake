# Third-party and ngen dependencies, all fetched at configure time so a clone builds with no other step.

include(FetchContent)

# ngen_core: ngen::Error and the handle types. Set FETCHCONTENT_SOURCE_DIR_NGEN_CORE to a local
# checkout to build against it in place of the pinned tag.
FetchContent_Declare(ngen_core
    GIT_REPOSITORY https://github.com/nfactorial/ngen_core.git
    GIT_TAG        v0.1.0
    GIT_SHALLOW    TRUE
)
FetchContent_MakeAvailable(ngen_core)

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

# GoogleTest and GoogleMock, for the unit tests.
if (NGEN_BUILD_TESTS)
    set(INSTALL_GTEST OFF CACHE BOOL "" FORCE)
    set(gtest_force_shared_crt ON CACHE BOOL "" FORCE)

    FetchContent_Declare(googletest
        GIT_REPOSITORY https://github.com/google/googletest.git
        GIT_TAG        v1.17.0
        GIT_SHALLOW    TRUE
    )
    FetchContent_MakeAvailable(googletest)
endif()
