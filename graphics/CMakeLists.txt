# Spec: build. Behaviour changes go through it.
cmake_minimum_required(VERSION 3.24)

# Already in the build: a game or the root added it first.
if (TARGET ngen_rhi)
    return()
endif()

project(ngen_graphics LANGUAGES CXX)

option(NGEN_BUILD_TESTS     "Build the unit tests." ${PROJECT_IS_TOP_LEVEL})
option(NGEN_BUILD_EXAMPLES  "Build the examples." ${PROJECT_IS_TOP_LEVEL})
# A library for desktop development builds: it compiles Slang in the running game.
set(NGEN_MATERIAL_RELOAD_DEFAULT ON)
if (ANDROID OR IOS)
    set(NGEN_MATERIAL_RELOAD_DEFAULT OFF)
endif()
option(NGEN_BUILD_MATERIAL_RELOAD "Build ngen_material_reload, which reloads materials whose source is saved."
       ${NGEN_MATERIAL_RELOAD_DEFAULT})

include(../cmake/module.cmake)
ngen_add_needed_module(../core)
ngen_add_needed_module(../platform)

# Vulkan comes from the LunarG SDK; FindVulkan locates it through the VULKAN_SDK environment variable. On Android it
# resolves to the NDK's sysroot instead, and the SDK is used only for slangc (shaders.cmake). GLOBAL, so that every
# directory that links ngen::rhi_vulkan has its target, a game's included.
find_package(Vulkan REQUIRED GLOBAL)

# VulkanMemoryAllocator (header-only), for the Vulkan backend's memory. Its CMake project provides
# GPUOpen::VulkanMemoryAllocator.
include(FetchContent)
FetchContent_Declare(VulkanMemoryAllocator
    GIT_REPOSITORY https://github.com/GPUOpen-LibrariesAndSDKs/VulkanMemoryAllocator.git
    GIT_TAG        v3.3.0
    GIT_SHALLOW    TRUE
)
FetchContent_MakeAvailable(VulkanMemoryAllocator)

if (NGEN_BUILD_TESTS)
    enable_testing()
    include(../cmake/fetch_googletest.cmake)
endif()

# Where the scripts several graphics libraries use are, for a test that includes them in a project of its own.
set(NGEN_GRAPHICS_CMAKE_DIRECTORY ${CMAKE_CURRENT_LIST_DIR}/cmake)

include(cmake/shaders.cmake)
# Included with the library off too, because a project calls ngen_use_material_reload with no condition.
include(material_reload/cmake/material_reload.cmake)

add_subdirectory(rhi)
add_subdirectory(rhi_vulkan)
add_subdirectory(renderer)
if (NGEN_BUILD_MATERIAL_RELOAD)
    add_subdirectory(material_reload)
endif()

# Last, because the examples link every graphics library.
if (NGEN_BUILD_EXAMPLES)
    add_subdirectory(examples)
endif()
