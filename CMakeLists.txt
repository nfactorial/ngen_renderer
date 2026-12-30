# Spec: build. Behaviour changes go through it.
cmake_minimum_required(VERSION 3.24)

project(ngen_renderer LANGUAGES CXX)

option(NGEN_BUILD_EXAMPLE   "Build the example application." ON)
option(NGEN_BUILD_TESTS     "Build the unit tests." ON)
# A library for desktop development builds: it compiles Slang in the running game.
set(NGEN_MATERIAL_RELOAD_DEFAULT ON)
if (ANDROID OR IOS)
    set(NGEN_MATERIAL_RELOAD_DEFAULT OFF)
endif()
option(NGEN_BUILD_MATERIAL_RELOAD "Build ngen_material_reload, which reloads materials whose source is saved."
       ${NGEN_MATERIAL_RELOAD_DEFAULT})

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# Vulkan comes from the LunarG SDK; FindVulkan locates it through the VULKAN_SDK environment variable. On Android it
# resolves to the NDK's sysroot instead, and the SDK is used only for slangc (cmake/shaders.cmake).
find_package(Vulkan REQUIRED)

include(cmake/dependencies.cmake)
include(cmake/shaders.cmake)
include(cmake/materials.cmake)
include(cmake/material_reload.cmake)

if (NGEN_BUILD_TESTS)
    enable_testing()
endif()

add_subdirectory(ngen_platform)
add_subdirectory(ngen_rhi)
add_subdirectory(ngen_rhi_vulkan)
add_subdirectory(ngen_renderer)
if (NGEN_BUILD_MATERIAL_RELOAD)
    add_subdirectory(ngen_material_reload)
endif()

if (NGEN_BUILD_EXAMPLE)
    add_subdirectory(example)
endif()
