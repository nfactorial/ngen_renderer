# Spec: material-reload. Behaviour changes go through it.
# Configures reload_parent, a project that adds ngen with add_subdirectory and calls ngen_copy_slang_runtime from a
# folder beside it, and builds its program: on Windows Slang's three libraries are then beside it. Configured again with
# NGEN_BUILD_MATERIAL_RELOAD off, the project has no ngen::material_reload.
# Run with: cmake -DNGEN_SOURCE_DIR=<ngen> -DCHILD_PROJECT_SCRIPT=<child_project.cmake> -DSDL3_STUB_DIRECTORY=<dir>
#           -DWORK_DIR=<dir> -DVMA_SOURCE_DIR=<dir> -DSLANGC=<slangc> and child_project.cmake's variables
#           -P reload_parent.cmake
file(REMOVE_RECURSE "${WORK_DIR}")

include("${CHILD_PROJECT_SCRIPT}")
set(PROJECT_DIRECTORY "${CMAKE_CURRENT_LIST_DIR}/reload_parent")
set(PROJECT_ARGUMENTS
    -DNGEN_SOURCE_DIR=${NGEN_SOURCE_DIR}
    -DNGEN_BUILD_TESTS=OFF -DNGEN_BUILD_EXAMPLES=OFF
    -DSDL3_DIR=${SDL3_STUB_DIRECTORY}
    -DFETCHCONTENT_SOURCE_DIR_VULKANMEMORYALLOCATOR=${VMA_SOURCE_DIR}
    -DSLANGC_EXECUTABLE=${SLANGC})

configureProject()
if (NOT configureResult EQUAL 0 OR NOT configureOutput MATCHES "game: ngen::material_reload is built")
    message(FATAL_ERROR "The project was not configured with ngen::material_reload:\n${configureOutput}")
endif()
expectBuilt(game)
if (CMAKE_HOST_WIN32)
    foreach (name IN ITEMS slang.dll slang-compiler.dll slang-glslang.dll)
        if (NOT EXISTS "${WORK_DIR}/build/bin/${name}")
            message(FATAL_ERROR "Building the program put no ${name} beside it:\n${buildOutput}")
        endif()
    endforeach()
endif()

configureProject(-DNGEN_BUILD_MATERIAL_RELOAD=OFF)
if (NOT configureResult EQUAL 0 OR NOT configureOutput MATCHES "game: ngen::material_reload is not built")
    message(FATAL_ERROR "The project was not configured without ngen::material_reload:\n${configureOutput}")
endif()
