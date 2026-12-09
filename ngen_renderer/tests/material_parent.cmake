# Spec: material. Behaviour changes go through it.
# Configures material_parent, a project that adds ngen with add_subdirectory, and builds its material: proves
# ngen_compile_material is available to such a project and finds ngen's shaders from there.
# Run with: cmake -DSOURCE_ROOT=<ngen> -DWORK_DIR=<dir> -DVMA_SOURCE_DIR=<dir> -DSLANGC=<slangc> and
#           child_project.cmake's variables -P material_parent.cmake
file(REMOVE_RECURSE "${WORK_DIR}")

include("${CMAKE_CURRENT_LIST_DIR}/child_project.cmake")
execute_process(
    COMMAND "${CMAKE_COMMAND}" -S "${SOURCE_ROOT}/ngen_renderer/tests/material_parent" -B "${WORK_DIR}"
            ${childConfigureArguments}
            -DNGEN_SOURCE_DIR=${SOURCE_ROOT} -DTEST_SHADERS=${SOURCE_ROOT}/ngen_renderer/tests/shaders
            -DNGEN_BUILD_TESTS=OFF -DNGEN_BUILD_EXAMPLE=OFF
            -DSDL3_DIR=${SOURCE_ROOT}/ngen_renderer/tests/material_parent/sdl3_stub
            -DFETCHCONTENT_SOURCE_DIR_VULKANMEMORYALLOCATOR=${VMA_SOURCE_DIR}
            -DSLANGC_EXECUTABLE=${SLANGC}
    RESULT_VARIABLE result
    OUTPUT_VARIABLE output
    ERROR_VARIABLE output
)
if (NOT result EQUAL 0)
    message(FATAL_ERROR "Configuring the parent project failed:\n${output}")
endif()

execute_process(
    COMMAND "${CMAKE_COMMAND}" --build "${WORK_DIR}" ${childBuildArguments} --target parent_material
    RESULT_VARIABLE result
    OUTPUT_VARIABLE output
    ERROR_VARIABLE output
)
if (NOT result EQUAL 0)
    message(FATAL_ERROR "Building the parent project's material failed:\n${output}")
endif()
if (NOT EXISTS "${WORK_DIR}/parent_material.spv")
    message(FATAL_ERROR "The parent project's build made no parent_material.spv:\n${output}")
endif()
