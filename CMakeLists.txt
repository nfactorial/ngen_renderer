# Spec: build. Behaviour changes go through it.
# The whole engine: every module together. A project that wants one module adds that module's folder instead.
cmake_minimum_required(VERSION 3.24)

project(ngen LANGUAGES CXX)

option(NGEN_BUILD_TESTS     "Build the unit tests." ${PROJECT_IS_TOP_LEVEL})
option(NGEN_BUILD_EXAMPLES  "Build the examples." ${PROJECT_IS_TOP_LEVEL})
option(NGEN_BUILD_GRAPHICS  "Build the graphics module, and the platform module it needs." ON)
option(NGEN_BUILD_AUDIO     "Build the audio module." ON)

include(cmake/module.cmake)

if (NGEN_BUILD_TESTS)
    enable_testing()
endif()

# Where the modules are built. In a game it is not add_subdirectory's default, which the game's own add_subdirectory of
# one of these folders takes, and CMake lets a build folder be used once only.
set(moduleDirectory ${CMAKE_CURRENT_BINARY_DIR})
if (NOT PROJECT_IS_TOP_LEVEL)
    set(moduleDirectory ${CMAKE_CURRENT_BINARY_DIR}/modules)
endif()

add_subdirectory(core ${moduleDirectory}/core)

if (NGEN_BUILD_GRAPHICS)
    add_subdirectory(platform ${moduleDirectory}/platform)
endif()
if (NGEN_BUILD_AUDIO)
    add_subdirectory(audio ${moduleDirectory}/audio)
endif()
if (NGEN_BUILD_GRAPHICS)
    add_subdirectory(graphics ${moduleDirectory}/graphics)

    # Projects that add the modules, so they need platform and graphics.
    if (NGEN_BUILD_TESTS)
        add_subdirectory(tests)
    endif()
endif()
