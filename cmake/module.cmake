# Spec: build. Behaviour changes go through it.
# What every module's project sets up. Each module's CMakeLists.txt includes it after project(), and so does the root's,
# for what its tests use.

# This folder, for the tests that configure a project of their own (testing/).
set(NGEN_CMAKE_DIRECTORY ${CMAKE_CURRENT_LIST_DIR})

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# ngen_add_needed_module(<folder>)
# Adds the module in <folder>, relative to the current source folder, without its tests and examples: those are for the
# module that was configured, or that a game added. A module already in the build defines nothing the second time.
function(ngen_add_needed_module folder)
    cmake_path(ABSOLUTE_PATH folder BASE_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR} NORMALIZE)
    cmake_path(GET folder FILENAME name)
    # Variables of this function, so they hide the options from that module alone.
    set(NGEN_BUILD_TESTS OFF)
    set(NGEN_BUILD_EXAMPLES OFF)
    # Its folder is outside this one, so CMake has no build folder to give it.
    add_subdirectory(${folder} ${CMAKE_CURRENT_BINARY_DIR}/ngen_${name})
endfunction()
