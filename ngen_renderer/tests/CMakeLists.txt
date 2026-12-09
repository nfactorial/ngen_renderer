add_executable(ngen_renderer_tests
    material_tests.cpp
    render_graph_tests.cpp
    renderer_tests.cpp
    vulkan_renderer_tests.cpp
)

target_link_libraries(ngen_renderer_tests PRIVATE
    ngen::renderer
    ngen::rhi_vulkan
    ngen::platform
    ${NGEN_SDL3_TARGET}
    GTest::gtest_main
)

# The gpu tests' own Slang modules: a vertex shader that reads the renderer's Frame group, and a mesh shader that
# reads the Frame and camera groups and the world matrix in its push constants.
set(TEST_FRAME_SHADER_OUTPUT ${CMAKE_CURRENT_BINARY_DIR}/shaders/test_frame.spv)
ngen_compile_slang(${CMAKE_CURRENT_SOURCE_DIR}/shaders/test_frame.slang ${TEST_FRAME_SHADER_OUTPUT})
set(TEST_MESH_SHADER_OUTPUT ${CMAKE_CURRENT_BINARY_DIR}/shaders/test_mesh.spv)
ngen_compile_slang(${CMAKE_CURRENT_SOURCE_DIR}/shaders/test_mesh.slang ${TEST_MESH_SHADER_OUTPUT})
add_custom_target(ngen_renderer_test_shaders DEPENDS ${TEST_FRAME_SHADER_OUTPUT} ${TEST_MESH_SHADER_OUTPUT})
add_dependencies(ngen_renderer_tests ngen_renderer_test_shaders)
target_compile_definitions(ngen_renderer_tests PRIVATE
    NGEN_TEST_FRAME_SHADER_PATH="${TEST_FRAME_SHADER_OUTPUT}"
    NGEN_TEST_MESH_SHADER_PATH="${TEST_MESH_SHADER_OUTPUT}"
)

# The test materials, built through ngen_compile_material: one for each built-in model, and one for a test-only model
# given by path.
set(TEST_MATERIAL_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR}/shaders/materials)
set(TEST_UNLIT_MATERIAL ${TEST_MATERIAL_DIRECTORY}/unlit_textured.spv)
set(TEST_STANDARD_MATERIAL ${TEST_MATERIAL_DIRECTORY}/standard_plain.spv)
set(TEST_MODEL_MATERIAL ${TEST_MATERIAL_DIRECTORY}/test_model_material.spv)
ngen_compile_material(shaders/materials/unlit_textured.slang MODEL unlit OUTPUT ${TEST_UNLIT_MATERIAL})
ngen_compile_material(shaders/materials/standard_plain.slang MODEL standard OUTPUT ${TEST_STANDARD_MATERIAL})
ngen_compile_material(shaders/materials/test_model_material.slang MODEL shaders/models/test_model.slang
                      OUTPUT ${TEST_MODEL_MATERIAL})
add_custom_target(ngen_renderer_test_materials
    DEPENDS ${TEST_UNLIT_MATERIAL} ${TEST_STANDARD_MATERIAL} ${TEST_MODEL_MATERIAL})
add_dependencies(ngen_renderer_tests ngen_renderer_test_materials)
target_compile_definitions(ngen_renderer_tests PRIVATE
    NGEN_TEST_UNLIT_MATERIAL_PATH="${TEST_UNLIT_MATERIAL}"
    NGEN_TEST_STANDARD_MATERIAL_PATH="${TEST_STANDARD_MATERIAL}"
    NGEN_TEST_MODEL_MATERIAL_PATH="${TEST_MODEL_MATERIAL}"
)

include(GoogleTest)
# Tests on a real Vulkan device carry the gpu label.
gtest_discover_tests(ngen_renderer_tests
    TEST_FILTER "VulkanRenderer*"
    PROPERTIES LABELS gpu
)
gtest_discover_tests(ngen_renderer_tests
    TEST_FILTER "-VulkanRenderer*"
)

# Each test material is valid SPIR-V for Vulkan 1.1.
find_program(SPIRV_VAL_EXECUTABLE spirv-val HINTS "$ENV{VULKAN_SDK}/Bin" "$ENV{VULKAN_SDK}/bin" REQUIRED)
foreach (entry IN ITEMS "Unlit;${TEST_UNLIT_MATERIAL}" "Standard;${TEST_STANDARD_MATERIAL}"
                       "TestModel;${TEST_MODEL_MATERIAL}")
    list(GET entry 0 name)
    list(GET entry 1 spirv)
    add_test(NAME MaterialBuild.${name}MaterialIsValidSpirvForVulkan11
        COMMAND ${SPIRV_VAL_EXECUTABLE} --target-env vulkan1.1 ${spirv})
endforeach()

# ngen_compile_material's build behaviour, in projects of their own that the tests configure and build. Each works in
# its own folder, so they can run at once.
foreach (entry IN ITEMS "rebuild;OutputIsRebuiltWhenForwardShadingModelOrMaterialSourceChanges"
                       "no_export;MaterialThatExportsNoMaterialFailsTheBuild"
                       "wrong_model;MaterialForAnotherModelsInterfaceFailsTheBuild")
    list(GET entry 0 check)
    list(GET entry 1 name)
    add_test(NAME MaterialBuild.${name}
        COMMAND ${CMAKE_COMMAND}
            -DCHECK=${check}
            -DSOURCE_ROOT=${PROJECT_SOURCE_DIR}
            -DWORK_DIR=${CMAKE_CURRENT_BINARY_DIR}/material_build/${check}
            -DGENERATOR=${CMAKE_GENERATOR}
            -DPLATFORM=${CMAKE_GENERATOR_PLATFORM}
            -DTOOLSET=${CMAKE_GENERATOR_TOOLSET}
            -DGENERATOR_INSTANCE=${CMAKE_GENERATOR_INSTANCE}
            -DMAKE_PROGRAM=${CMAKE_MAKE_PROGRAM}
            -DCONFIG=$<CONFIG>
            -DSLANGC=${SLANGC_EXECUTABLE}
            -P ${CMAKE_CURRENT_SOURCE_DIR}/material_build.cmake
    )
endforeach()
add_test(NAME MaterialBuild.AvailableToAProjectThatAddsNgenWithAddSubdirectory
    COMMAND ${CMAKE_COMMAND}
        -DSOURCE_ROOT=${PROJECT_SOURCE_DIR}
        -DWORK_DIR=${CMAKE_CURRENT_BINARY_DIR}/material_parent
        -DGENERATOR=${CMAKE_GENERATOR}
        -DPLATFORM=${CMAKE_GENERATOR_PLATFORM}
        -DTOOLSET=${CMAKE_GENERATOR_TOOLSET}
        -DGENERATOR_INSTANCE=${CMAKE_GENERATOR_INSTANCE}
        -DMAKE_PROGRAM=${CMAKE_MAKE_PROGRAM}
        -DCXX_COMPILER=${CMAKE_CXX_COMPILER}
        -DCONFIG=$<CONFIG>
        -DVMA_SOURCE_DIR=${vulkanmemoryallocator_SOURCE_DIR}
        -DSLANGC=${SLANGC_EXECUTABLE}
        -P ${CMAKE_CURRENT_SOURCE_DIR}/material_parent.cmake
)
