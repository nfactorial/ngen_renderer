add_library(ngen_platform_sdl STATIC
    source/event_loop.cpp
    source/sdl_window.cpp
)
add_library(ngen::platform_sdl ALIAS ngen_platform_sdl)

target_include_directories(ngen_platform_sdl PUBLIC include)

# sdl_window.h exposes SDL types, so SDL3 is part of this target's public interface.
target_link_libraries(ngen_platform_sdl PUBLIC ngen::platform ${NGEN_SDL3_TARGET})
