# Spec: platform. Behaviour changes go through it.

# SDL3: an installed SDL3 (found through its CMake config package, e.g. via CMAKE_PREFIX_PATH or SDL3_DIR)
# is used when available; otherwise it is downloaded and built as a static library, pinned to the newest
# 3.2 release. An Android build always fetches it: SDL checks at launch that its Java and native code are the
# same release, and the Java sources of the Android example are release-3.2.30's.
if (NOT ANDROID)
    # GLOBAL, so that every directory that links ngen::platform_sdl has SDL's target, a game's included.
    find_package(SDL3 CONFIG QUIET GLOBAL)
endif()

if (ANDROID OR NOT SDL3_FOUND)
    message(STATUS "Fetching SDL3 from source")

    set(SDL_SHARED OFF CACHE BOOL "" FORCE)
    set(SDL_STATIC ON CACHE BOOL "" FORCE)
    set(SDL_TEST_LIBRARY OFF CACHE BOOL "" FORCE)

    include(FetchContent)
    FetchContent_Declare(SDL3
        GIT_REPOSITORY https://github.com/libsdl-org/SDL.git
        GIT_TAG        release-3.2.30
        GIT_SHALLOW    TRUE
    )
    FetchContent_MakeAvailable(SDL3)
endif()

if (TARGET SDL3::SDL3)
    set(sdl3Target SDL3::SDL3)
elseif (TARGET SDL3::SDL3-static)
    set(sdl3Target SDL3::SDL3-static)
else()
    message(FATAL_ERROR "SDL3 was found but provides neither SDL3::SDL3 nor SDL3::SDL3-static.")
endif()

add_library(ngen_platform_sdl STATIC
    source/event_loop.cpp
    source/sdl_window.cpp
)
add_library(ngen::platform_sdl ALIAS ngen_platform_sdl)

target_include_directories(ngen_platform_sdl PUBLIC include)

# sdl_window.h exposes SDL types, so SDL3 is part of this target's public interface.
target_link_libraries(ngen_platform_sdl PUBLIC ngen::platform ${sdl3Target})

if (NGEN_BUILD_TESTS)
    # The library with its internal headers, for the platform tests, which name none of its folders themselves.
    add_library(ngen_platform_sdl_test_support INTERFACE)
    target_include_directories(ngen_platform_sdl_test_support INTERFACE ${CMAKE_CURRENT_SOURCE_DIR}/source)
    target_link_libraries(ngen_platform_sdl_test_support INTERFACE ngen::platform_sdl)
endif()
