# Spec: material. Behaviour changes go through it.
# Builds materials in material_build's project, from copies of ngen's sources, and checks one behaviour of
# ngen_compile_material, named by CHECK:
# - rebuild: each output is rebuilt when forward.slang, lighting.slang,
#   shading.slang, its model's source or its material's source
#   changes, and not when nothing has.
# - no_export: a material that exports no Material fails the build, at the link.
# - wrong_model: a material written for another model's interface fails the build.
# Run with: cmake -DCHECK=<check> -DSOURCE_ROOT=<ngen> -DWORK_DIR=<dir> -DSLANGC=<slangc> and child_project.cmake's
#           variables (its project enables no language, so CXX_COMPILER is not given) -P material_build.cmake
file(REMOVE_RECURSE "${WORK_DIR}")
set(copy "${WORK_DIR}/ngen")
set(shaders "${WORK_DIR}/shaders")
file(COPY "${SOURCE_ROOT}/cmake/shaders.cmake" "${SOURCE_ROOT}/cmake/materials.cmake" DESTINATION "${copy}/cmake")
file(COPY "${SOURCE_ROOT}/ngen_renderer/shaders/material" "${SOURCE_ROOT}/ngen_renderer/shaders/lighting"
     DESTINATION "${copy}/ngen_renderer/shaders")
file(COPY "${SOURCE_ROOT}/ngen_renderer/tests/shaders/materials" "${SOURCE_ROOT}/ngen_renderer/tests/shaders/models"
     DESTINATION "${shaders}")

include("${CMAKE_CURRENT_LIST_DIR}/child_project.cmake")
execute_process(
    COMMAND "${CMAKE_COMMAND}" -S "${SOURCE_ROOT}/ngen_renderer/tests/material_build" -B "${WORK_DIR}/build"
            ${childConfigureArguments}
            -DNGEN_COPY=${copy} -DTEST_SHADERS=${shaders} -DSLANGC_EXECUTABLE=${SLANGC}
    RESULT_VARIABLE result
    OUTPUT_VARIABLE output
    ERROR_VARIABLE output
)
if (NOT result EQUAL 0)
    message(FATAL_ERROR "Configuring the test project failed:\n${output}")
endif()

# Builds the target, setting buildResult and buildOutput.
function(build target)
    execute_process(
        COMMAND "${CMAKE_COMMAND}" --build "${WORK_DIR}/build" ${childBuildArguments} --target ${target}
        RESULT_VARIABLE result
        OUTPUT_VARIABLE output
        ERROR_VARIABLE output
    )
    set(buildResult ${result} PARENT_SCOPE)
    set(buildOutput "${output}" PARENT_SCOPE)
endfunction()

# A macro, so buildOutput reaches its caller.
macro(expectBuilt target)
    build(${target})
    if (NOT buildResult EQUAL 0)
        message(FATAL_ERROR "Building ${target} failed:\n${buildOutput}")
    endif()
    if (NOT EXISTS "${WORK_DIR}/build/${target}.spv")
        message(FATAL_ERROR "Building ${target} made no ${target}.spv:\n${buildOutput}")
    endif()
endmacro()

# Touches `file`, rebuilds `target` and checks its output was linked again.
function(expectRelinkedAfterTouching file target)
    file(TOUCH_NOCREATE "${file}")
    expectBuilt(${target})
    if (NOT buildOutput MATCHES "Linking material ${target}\\.spv")
        message(FATAL_ERROR "Touching ${file} did not rebuild ${target}.spv:\n${buildOutput}")
    endif()
endfunction()

# Builds the target, which must fail with slangc's error matching `pattern`.
function(expectFailure target pattern)
    build(${target})
    if (buildResult EQUAL 0)
        message(FATAL_ERROR "Building ${target} succeeded; it must fail:\n${buildOutput}")
    endif()
    if (NOT buildOutput MATCHES "${pattern}")
        message(FATAL_ERROR "Building ${target} failed without an error matching '${pattern}':\n${buildOutput}")
    endif()
    if (EXISTS "${WORK_DIR}/build/${target}.spv")
        message(FATAL_ERROR "Building ${target} failed but left ${target}.spv")
    endif()
endfunction()

if (CHECK STREQUAL "rebuild")
    foreach (target IN ITEMS unlit_textured test_model_material)
        expectBuilt(${target})
        expectBuilt(${target})
        if (buildOutput MATCHES "Linking material")
            message(FATAL_ERROR "Building ${target} again with nothing changed linked it again:\n${buildOutput}")
        endif()
    endforeach()

    set(materialShaders "${copy}/ngen_renderer/shaders/material")
    expectRelinkedAfterTouching("${materialShaders}/forward.slang" unlit_textured)
    expectRelinkedAfterTouching("${copy}/ngen_renderer/shaders/lighting/lighting.slang" unlit_textured)
    expectRelinkedAfterTouching("${materialShaders}/shading.slang" unlit_textured)
    expectRelinkedAfterTouching("${materialShaders}/unlit.slang" unlit_textured)
    expectRelinkedAfterTouching("${shaders}/materials/unlit_textured.slang" unlit_textured)
    expectRelinkedAfterTouching("${shaders}/models/test_model.slang" test_model_material)
    expectRelinkedAfterTouching("${shaders}/materials/test_model_material.slang" test_model_material)
elseif (CHECK STREQUAL "no_export")
    expectFailure(no_export "E45001")
elseif (CHECK STREQUAL "wrong_model")
    expectFailure(wrong_model "error\\[E[0-9]+\\]")
else()
    message(FATAL_ERROR "Unknown CHECK '${CHECK}'")
endif()
