# Spec: build. Behaviour changes go through it.
# In a folder beside ngen's, which has an imported target a module found only when it is a global one.
foreach (package IN ITEMS SDL3::SDL3 Vulkan::Vulkan)
    if (NOT TARGET ${package})
        message(FATAL_ERROR "The game's folder has no ${package}, which the libraries it links need")
    endif()
endforeach()

add_executable(game main.cpp)
target_link_libraries(game PRIVATE ngen::platform_sdl ngen::rhi_vulkan)
