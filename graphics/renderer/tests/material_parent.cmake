# Spec: material-build. Behaviour changes go through it.
# Configures material_parent, a project that adds the graphics module with add_subdirectory and has two sibling
# subdirectories that each build a material: proves ngen_compile_material is available to such a project, finds ngen's
# shaders from there, and compiles ngen's modules once for both, linking both after them, and that a layout header's paths
# are from the top project's root.
# Run with: cmake -DNGEN_GRAPHICS_DIRECTORY=<graphics> -DWORK_DIR=<dir> -DVMA_SOURCE_DIR=<dir> -DSLANGC=<slangc> and
#           child_project_arguments.cmake's -P material_parent.cmake
file(REMOVE_RECURSE "${WORK_DIR}")

include("${CHILD_PROJECT_SCRIPT}")
set(PROJECT_DIRECTORY "${CMAKE_CURRENT_LIST_DIR}/material_parent")
set(PROJECT_ARGUMENTS
    -DNGEN_GRAPHICS_DIRECTORY=${NGEN_GRAPHICS_DIRECTORY} -DTEST_SHADERS=${CMAKE_CURRENT_LIST_DIR}/shaders
    -DSDL3_DIR=${SDL3_STUB_DIRECTORY}
    -DFETCHCONTENT_SOURCE_DIR_VULKANMEMORYALLOCATOR=${VMA_SOURCE_DIR}
    -DSLANGC_EXECUTABLE=${SLANGC})

expectConfigured()
expectBuilt(parent_materials)
foreach (name IN ITEMS first second)
    if (NOT EXISTS "${WORK_DIR}/build/${name}/${name}_material.spv")
        message(FATAL_ERROR "The parent project's build made no ${name}_material.spv:\n${buildOutput}")
    endif()
endforeach()

# The material built from a subproject is named from the top project's root, material_parent.
file(READ "${WORK_DIR}/build/first/first_material.h" header)
string(FIND "${header}" "kSource{\"../shaders/materials/unlit_textured.slang\", \"\"};" position)
if (position EQUAL -1)
    message(FATAL_ERROR "first_material.h does not name its source from the top project's root:\n${header}")
endif()

# Each of ngen's modules is compiled once for both materials, and both link the shared files.
foreach (module IN ITEMS lighting mesh shading unlit standard)
    string(REGEX MATCHALL "Compiling Slang module ${module}\\.slang-module" compiles "${buildOutput}")
    list(LENGTH compiles count)
    if (NOT count EQUAL 1)
        message(FATAL_ERROR "${module}.slang-module was compiled ${count} times, not once:\n${buildOutput}")
    endif()
endforeach()
