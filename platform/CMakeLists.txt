add_library(ngen_platform STATIC
    source/error.cpp
    source/fake_window.cpp
)
add_library(ngen::platform ALIAS ngen_platform)

target_include_directories(ngen_platform PUBLIC include)

# The SDL3 implementation, SdlWindow, is a target of its own so that this one needs no SDL3.
add_subdirectory(sdl)

if (NGEN_BUILD_TESTS)
    add_subdirectory(tests)
endif()
