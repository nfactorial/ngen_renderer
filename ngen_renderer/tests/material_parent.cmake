# Spec: material-build. Behaviour changes go through it.
# Configures material_parent, a project that adds ngen with add_subdirectory and has two sibling subdirectories that each
# build a material: proves ngen_compile_material is available to such a project, finds ngen's shaders from there, and
# compiles ngen's modules once for both, linking both after them, and that a layout header's paths are from the top
# project's root.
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
    COMMAND "${CMAKE_COMMAND}" --build "${WORK_DIR}" ${childBuildArguments} --target parent_materials
    RESULT_VARIABLE result
    OUTPUT_VARIABLE output
    ERROR_VARIABLE output
)
if (NOT result EQUAL 0)
    message(FATAL_ERROR "Building the parent project's materials failed:\n${output}")
endif()
foreach (name IN ITEMS first second)
    if (NOT EXISTS "${WORK_DIR}/${name}/${name}_material.spv")
        message(FATAL_ERROR "The parent project's build made no ${name}_material.spv:\n${output}")
    endif()
endforeach()

# The material built from a subproject is named from the top project's root, material_parent.
file(READ "${WORK_DIR}/first/first_material.h" header)
string(FIND "${header}" "kSource{\"../shaders/materials/unlit_textured.slang\", \"\"};" position)
if (position EQUAL -1)
    message(FATAL_ERROR "first_material.h does not name its source from the top project's root:\n${header}")
endif()

# Each of ngen's modules is compiled once for both materials, and both link the shared files.
foreach (module IN ITEMS lighting mesh shading unlit standard)
    string(REGEX MATCHALL "Compiling Slang module ${module}\\.slang-module" compiles "${output}")
    list(LENGTH compiles count)
    if (NOT count EQUAL 1)
        message(FATAL_ERROR "${module}.slang-module was compiled ${count} times, not once:\n${output}")
    endif()
endforeach()
