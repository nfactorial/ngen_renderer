# What more than one test program needs to draw a material into an image and read it back (material_draw.h), through the
# offscreen fixture of the Vulkan backend's tests. A test program that links it names no folder itself. It can include the
# FakeDevice fixtures' checked_fake_device.h too.
add_library(ngen_renderer_test_support INTERFACE)
target_include_directories(ngen_renderer_test_support INTERFACE ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(ngen_renderer_test_support INTERFACE
    ngen::renderer
    ngen_rhi_vulkan_test_support
    GTest::gtest
)

# What the tests of other libraries use of this folder. Cache variables, because their directories do not inherit this
# one's.
set(NGEN_RENDERER_TEST_SHADER_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}/shaders CACHE INTERNAL
    "The renderer's test shaders")
set(NGEN_TEST_CHILD_PROJECT_SCRIPT ${CMAKE_CURRENT_SOURCE_DIR}/child_project.cmake CACHE INTERNAL
    "What a test script configures and builds a project of its own with")
set(NGEN_TEST_SDL3_STUB_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}/material_parent/sdl3_stub CACHE INTERNAL
    "An SDL3 package that stands in for SDL3 in such a project")

add_executable(ngen_renderer_tests
    frame_constants_tests.cpp
    lighting_tests.cpp
    material_bindings_tests.cpp
    material_shading_tests.cpp
    material_build_tests.cpp
    material_creation_tests.cpp
    material_instance_tests.cpp
    material_lifetime_tests.cpp
    material_pipeline_tests.cpp
    material_replacement_tests.cpp
    parameter_storage_tests.cpp
    render_graph_tests.cpp
    renderer_configuration_tests.cpp
    renderer_draw_item_tests.cpp
    renderer_failure_tests.cpp
    renderer_frame_group_tests.cpp
    renderer_frame_hook_tests.cpp
    renderer_device_resources_tests.cpp
    renderer_frame_steps_tests.cpp
    renderer_light_tests.cpp
    renderer_material_tests.cpp
    renderer_mesh_item_tests.cpp
    renderer_sprite_tests.cpp
    renderer_texture_action_tests.cpp
    tone_mapper_tests.cpp
    vertex_input_tests.cpp
    vulkan_renderer_tests.cpp
    vulkan_tone_mapper_tests.cpp
)

target_link_libraries(ngen_renderer_tests PRIVATE
    ngen_renderer_test_support
    ngen::platform_sdl
    ngen_allocation_counter
    GTest::gtest_main
)

# The tests of internal types include them from the library's source folder.
target_include_directories(ngen_renderer_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../source)

# The gpu tests' own Slang modules: a vertex shader that reads the renderer's Frame group, and one for a draw item
# with a group and push constants of its own.
set(TEST_FRAME_SHADER_OUTPUT ${CMAKE_CURRENT_BINARY_DIR}/shaders/test_frame.spv)
ngen_compile_slang(${CMAKE_CURRENT_SOURCE_DIR}/shaders/test_frame.slang ${TEST_FRAME_SHADER_OUTPUT})
set(TEST_DRAW_RESOURCES_SHADER_OUTPUT ${CMAKE_CURRENT_BINARY_DIR}/shaders/test_draw_resources.spv)
ngen_compile_slang(${CMAKE_CURRENT_SOURCE_DIR}/shaders/test_draw_resources.slang ${TEST_DRAW_RESOURCES_SHADER_OUTPUT})
add_custom_target(ngen_renderer_test_shaders
    DEPENDS ${TEST_FRAME_SHADER_OUTPUT} ${TEST_DRAW_RESOURCES_SHADER_OUTPUT})
add_dependencies(ngen_renderer_tests ngen_renderer_test_shaders)
target_compile_definitions(ngen_renderer_tests PRIVATE
    NGEN_TEST_FRAME_SHADER_PATH="${TEST_FRAME_SHADER_OUTPUT}"
    NGEN_TEST_DRAW_RESOURCES_SHADER_PATH="${TEST_DRAW_RESOURCES_SHADER_OUTPUT}"
)

# The test materials, built through ngen_compile_material: for each built-in model, for a test-only model given by
# path, for the helper and texture cases, and for the gpu shading tests, whose probes' pins are their parameters.
set(TEST_MATERIAL_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR}/shaders/materials)
set(TEST_UNLIT_MATERIAL ${TEST_MATERIAL_DIRECTORY}/unlit_textured.spv)
set(TEST_STANDARD_MATERIAL ${TEST_MATERIAL_DIRECTORY}/standard_plain.spv)
set(TEST_MODEL_MATERIAL ${TEST_MATERIAL_DIRECTORY}/test_model_material.spv)
set(TEST_HELPERS_MATERIAL ${TEST_MATERIAL_DIRECTORY}/unlit_helpers.spv)
ngen_compile_material(shaders/materials/unlit_textured.slang MODEL unlit OUTPUT ${TEST_UNLIT_MATERIAL})
ngen_compile_material(shaders/materials/standard_plain.slang MODEL standard OUTPUT ${TEST_STANDARD_MATERIAL})
ngen_compile_material(shaders/materials/test_model_material.slang MODEL shaders/models/test_model.slang
                      OUTPUT ${TEST_MODEL_MATERIAL})
ngen_compile_material(shaders/materials/unlit_helpers.slang MODEL unlit OUTPUT ${TEST_HELPERS_MATERIAL})
set(TEST_HELPED_MODEL_MATERIAL ${TEST_MATERIAL_DIRECTORY}/helped_model_material.spv)
ngen_compile_material(shaders/materials/helped_model_material.slang MODEL shaders/models/helped_model.slang
                      OUTPUT ${TEST_HELPED_MODEL_MATERIAL})
set(TEST_TEXTURE_ONLY_MATERIAL ${TEST_MATERIAL_DIRECTORY}/unlit_texture_only.spv)
ngen_compile_material(shaders/materials/unlit_texture_only.slang MODEL unlit OUTPUT ${TEST_TEXTURE_ONLY_MATERIAL})
set(TEST_UNLIT_PROBE_MATERIAL ${TEST_MATERIAL_DIRECTORY}/unlit_probe.spv)
ngen_compile_material(shaders/materials/unlit_probe.slang MODEL unlit OUTPUT ${TEST_UNLIT_PROBE_MATERIAL})
# unlit_probe's block with another colour, which replaces unlit_probe's shader in a gpu test.
set(TEST_UNLIT_PROBE_SWAPPED_MATERIAL ${TEST_MATERIAL_DIRECTORY}/unlit_probe_swapped.spv)
ngen_compile_material(shaders/materials/unlit_probe_swapped.slang MODEL unlit
                      OUTPUT ${TEST_UNLIT_PROBE_SWAPPED_MATERIAL})
set(TEST_STANDARD_PROBE_MATERIAL ${TEST_MATERIAL_DIRECTORY}/standard_probe.spv)
ngen_compile_material(shaders/materials/standard_probe.slang MODEL standard OUTPUT ${TEST_STANDARD_PROBE_MATERIAL})
set(TEST_STANDARD_DEFAULTS_MATERIAL ${TEST_MATERIAL_DIRECTORY}/standard_defaults.spv)
ngen_compile_material(shaders/materials/standard_defaults.slang MODEL standard OUTPUT ${TEST_STANDARD_DEFAULTS_MATERIAL})
set(TEST_UV_SETS_MATERIAL ${TEST_MATERIAL_DIRECTORY}/unlit_uv_sets.spv)
ngen_compile_material(shaders/materials/unlit_uv_sets.slang MODEL unlit OUTPUT ${TEST_UV_SETS_MATERIAL})
set(TEST_EVERY_RESOURCE_MATERIAL ${TEST_MATERIAL_DIRECTORY}/unlit_every_resource.spv)
ngen_compile_material(shaders/materials/unlit_every_resource.slang MODEL unlit OUTPUT ${TEST_EVERY_RESOURCE_MATERIAL})
add_custom_target(ngen_renderer_test_materials
    DEPENDS ${TEST_UNLIT_MATERIAL} ${TEST_STANDARD_MATERIAL} ${TEST_MODEL_MATERIAL} ${TEST_HELPERS_MATERIAL}
            ${TEST_HELPED_MODEL_MATERIAL} ${TEST_TEXTURE_ONLY_MATERIAL} ${TEST_UNLIT_PROBE_MATERIAL}
            ${TEST_STANDARD_PROBE_MATERIAL} ${TEST_STANDARD_DEFAULTS_MATERIAL} ${TEST_EVERY_RESOURCE_MATERIAL}
            ${TEST_UV_SETS_MATERIAL} ${TEST_UNLIT_PROBE_SWAPPED_MATERIAL})
add_dependencies(ngen_renderer_tests ngen_renderer_test_materials)
target_compile_definitions(ngen_renderer_tests PRIVATE
    NGEN_TEST_UNLIT_MATERIAL_PATH="${TEST_UNLIT_MATERIAL}"
    NGEN_TEST_STANDARD_MATERIAL_PATH="${TEST_STANDARD_MATERIAL}"
    NGEN_TEST_MODEL_MATERIAL_PATH="${TEST_MODEL_MATERIAL}"
    NGEN_TEST_HELPERS_MATERIAL_PATH="${TEST_HELPERS_MATERIAL}"
    NGEN_TEST_HELPED_MODEL_MATERIAL_PATH="${TEST_HELPED_MODEL_MATERIAL}"
    NGEN_TEST_TEXTURE_ONLY_MATERIAL_PATH="${TEST_TEXTURE_ONLY_MATERIAL}"
    NGEN_TEST_UNLIT_PROBE_PATH="${TEST_UNLIT_PROBE_MATERIAL}"
    NGEN_TEST_UNLIT_PROBE_SWAPPED_PATH="${TEST_UNLIT_PROBE_SWAPPED_MATERIAL}"
    NGEN_TEST_STANDARD_PROBE_PATH="${TEST_STANDARD_PROBE_MATERIAL}"
    NGEN_TEST_STANDARD_DEFAULTS_PATH="${TEST_STANDARD_DEFAULTS_MATERIAL}"
    NGEN_TEST_EVERY_RESOURCE_PATH="${TEST_EVERY_RESOURCE_MATERIAL}"
    NGEN_TEST_UV_SETS_PATH="${TEST_UV_SETS_MATERIAL}"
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
                       "TestModel;${TEST_MODEL_MATERIAL}" "Helpers;${TEST_HELPERS_MATERIAL}"
                       "HelpedModel;${TEST_HELPED_MODEL_MATERIAL}" "TextureOnly;${TEST_TEXTURE_ONLY_MATERIAL}"
                       "EveryResource;${TEST_EVERY_RESOURCE_MATERIAL}")
    list(GET entry 0 name)
    list(GET entry 1 spirv)
    add_test(NAME MaterialBuild.${name}MaterialIsValidSpirvForVulkan11
        COMMAND ${SPIRV_VAL_EXECUTABLE} --target-env vulkan1.1 ${spirv})
endforeach()

# Each linked test material declares one push-constant block (world at 0, lights at 64, 112 bytes), and only mesh.slang
# declares one.
find_program(SPIRV_DIS_EXECUTABLE spirv-dis HINTS "$ENV{VULKAN_SDK}/Bin" "$ENV{VULKAN_SDK}/bin" REQUIRED)
add_test(NAME MaterialBuild.LinkedMaterialsDeclareOnePushConstantBlockOfMeshData
    COMMAND ${CMAKE_COMMAND} -DSPIRV_DIS=${SPIRV_DIS_EXECUTABLE}
            "-DSPIRVS=${TEST_UNLIT_MATERIAL};${TEST_STANDARD_MATERIAL};${TEST_MODEL_MATERIAL};${TEST_HELPERS_MATERIAL};${TEST_HELPED_MODEL_MATERIAL}"
            -DSHADER_DIR=${NGEN_MATERIAL_SHADER_DIRECTORY}
            -P ${CMAKE_CURRENT_SOURCE_DIR}/mesh_push_constants.cmake)

# Each linked test material declares the forward shader's three specialization constants, with their defaults, and no
# other.
add_test(NAME MaterialBuild.LinkedMaterialsDeclareOnlyTheForwardShadersSpecializationConstants
    COMMAND ${CMAKE_COMMAND} -DSPIRV_DIS=${SPIRV_DIS_EXECUTABLE}
            "-DSPIRVS=${TEST_UNLIT_MATERIAL};${TEST_STANDARD_MATERIAL};${TEST_MODEL_MATERIAL};${TEST_HELPERS_MATERIAL};${TEST_HELPED_MODEL_MATERIAL}"
            -P ${CMAKE_CURRENT_SOURCE_DIR}/forward_constants.cmake)
# A pixel that is cut away is discarded after its alpha's fwidth is taken and before it is lit.
add_test(NAME MaterialBuild.LinkedMaterialDiscardsAfterTheFwidthAndBeforeLighting
    COMMAND ${CMAKE_COMMAND} -DSPIRV_DIS=${SPIRV_DIS_EXECUTABLE} -DSPIRV=${TEST_STANDARD_PROBE_MATERIAL}
            -P ${CMAKE_CURRENT_SOURCE_DIR}/forward_discards.cmake)

# Each shading model's kId and kDeferrable, read through the `Model` type a link resolves, as forward.slang sees it: a
# probe shader that writes them is linked with each model and its test material, and the check reads the SPIR-V.
set(PROBE_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR}/shaders/probe)
set(PROBE_SOURCE ${CMAKE_CURRENT_SOURCE_DIR}/shaders/probe/model_constants.slang)
set(probeOutputs)
# name; material output; model module; expected id; expected deferrable
foreach (entry IN ITEMS "Unlit|${TEST_UNLIT_MATERIAL}|${NGEN_SHARED_MODULE_DIRECTORY}/unlit.slang-module|0|true"
                       "Standard|${TEST_STANDARD_MATERIAL}|${NGEN_SHARED_MODULE_DIRECTORY}/standard.slang-module|1|true"
                       "TestModel|${TEST_MODEL_MATERIAL}|${TEST_MODEL_MATERIAL}.modules/test_model.slang-module|2|false"
                       "HelpedModel|${TEST_HELPED_MODEL_MATERIAL}|${TEST_HELPED_MODEL_MATERIAL}.modules/helped_model.slang-module|3|false")
    string(REPLACE "|" ";" entry "${entry}")
    list(GET entry 0 name)
    list(GET entry 1 material)
    list(GET entry 2 modelModule)
    list(GET entry 3 id)
    list(GET entry 4 deferrable)
    set(probe ${PROBE_DIRECTORY}/${name}.spv)
    cmake_path(GET material STEM materialName)
    add_custom_command(
        OUTPUT  ${probe}
        COMMAND ${CMAKE_COMMAND} -E make_directory ${PROBE_DIRECTORY}
        # The probe is given as source, as forward.slang is: slangc does not find the entry point in its module.
        COMMAND ${SLANGC_EXECUTABLE} -I ${NGEN_MATERIAL_SHADER_DIRECTORY} -I ${NGEN_LIGHTING_SHADER_DIRECTORY}
                -I ${CMAKE_CURRENT_SOURCE_DIR}/shaders/models
                ${PROBE_SOURCE}
                ${NGEN_SHARED_MODULE_DIRECTORY}/lighting.slang-module ${NGEN_SHARED_MODULE_DIRECTORY}/shading.slang-module
                ${modelModule} ${material}.modules/${materialName}.slang-module
                -target spirv -profile spirv_1_3 -entry probeMain -stage compute -o ${probe}
        DEPENDS ${PROBE_SOURCE} ${material} ngen_shared_slang_modules
        COMMENT "Linking probe ${name}.spv"
        VERBATIM
    )
    list(APPEND probeOutputs ${probe})
    add_test(NAME MaterialBuild.${name}ModelConstantsSurviveTheLink
        COMMAND ${CMAKE_COMMAND} -DSPIRV_DIS=${SPIRV_DIS_EXECUTABLE} -DSPIRV=${probe} -DID=${id} -DDEFERRABLE=${deferrable}
                -P ${CMAKE_CURRENT_SOURCE_DIR}/model_constants.cmake)
endforeach()

# A fragment shader that scales Standard's colour into the image's range, linked with the Standard probe material in
# place of forward.slang, for the gpu tests of the colour's limit.
set(TEST_SCALED_SHADE_SOURCE ${CMAKE_CURRENT_SOURCE_DIR}/shaders/probe/scaled_shade.slang)
set(TEST_SCALED_SHADE ${PROBE_DIRECTORY}/scaled_shade.spv)
add_custom_command(
    OUTPUT  ${TEST_SCALED_SHADE}
    COMMAND ${CMAKE_COMMAND} -E make_directory ${PROBE_DIRECTORY}
    COMMAND ${SLANGC_EXECUTABLE} -I ${NGEN_MATERIAL_SHADER_DIRECTORY} -I ${NGEN_LIGHTING_SHADER_DIRECTORY}
            ${TEST_SCALED_SHADE_SOURCE}
            ${NGEN_SHARED_MODULE_DIRECTORY}/lighting.slang-module ${NGEN_SHARED_MODULE_DIRECTORY}/mesh.slang-module
            ${NGEN_SHARED_MODULE_DIRECTORY}/shading.slang-module ${NGEN_SHARED_MODULE_DIRECTORY}/standard.slang-module
            ${TEST_STANDARD_PROBE_MATERIAL}.modules/standard_probe.slang-module
            -target spirv -profile spirv_1_3 -fvk-use-entrypoint-name -entry fragmentMain -stage fragment
            -o ${TEST_SCALED_SHADE}
    DEPENDS ${TEST_SCALED_SHADE_SOURCE} ${TEST_STANDARD_PROBE_MATERIAL} ngen_shared_slang_modules
    COMMENT "Linking probe scaled_shade.spv"
    VERBATIM
)
list(APPEND probeOutputs ${TEST_SCALED_SHADE})
add_custom_target(ngen_renderer_test_probes DEPENDS ${probeOutputs})
add_dependencies(ngen_renderer_tests ngen_renderer_test_probes)
target_compile_definitions(ngen_renderer_tests PRIVATE NGEN_TEST_SCALED_SHADE_PATH="${TEST_SCALED_SHADE}")

# ngen_compile_material's and ngen_compile_slang_module's build behaviour, in projects of their own that the tests
# configure and build. Each works in its own folder, so they can run at once.
foreach (entry IN ITEMS "rebuild;OutputIsRebuiltWhenForwardShadingModelOrMaterialSourceChanges"
                       "helpers;MaterialIsRebuiltWhenANestedHelperChanges"
                       "module;SlangModuleIsRebuiltWhenSourceImportOrIncludeChanges"
                       "model_path;ModelNamingNoBuiltInModelOrFileStopsConfigure"
                       "model_members;ShadingModelOmittingSurfaceIdOrDeferrableFailsTheBuild"
                       "no_export;MaterialThatExportsNoMaterialFailsTheBuild"
                       "resource_set;MaterialResourceOutsideItsSet2ParameterBlockFailsTheBuild"
                       "constant;MaterialWithASpecializationConstantOfItsOwnFailsTheBuild"
                       "block;MaterialBlockHoldingWhatNgenCannotBindFailsTheBuild")
    list(GET entry 0 check)
    list(GET entry 1 name)
    add_test(NAME MaterialBuild.${name}
        COMMAND ${CMAKE_COMMAND}
            -DCHECK=${check}
            -DNGEN_GRAPHICS_CMAKE_DIRECTORY=${NGEN_GRAPHICS_CMAKE_DIRECTORY}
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
# LAYOUT_HEADER's output and the macros that check a game's structs against it, in a project with a C++ compiler.
set(layoutChecks "matches|StructsAgreeingWithTheHeaderCompile"
                 "rewrite|HeaderIsWrittenAgainWhenTheSpirvIs"
                 "mismatches|StructMismatchingTheHeaderFailsTheBuild"
                 "unsupported|BlockHoldingWhatNgenCannotBindFailsTheBuild"
                 "usage|LayoutHeaderWithoutNamespaceOrTheReverseStopsConfigureWithUsage")
# Only Windows has drives.
if (WIN32)
    list(APPEND layoutChecks "other_drive|SourceOnAnotherDriveIsNamedByNoPathAndConfigureWarns")
endif()
foreach (entry IN LISTS layoutChecks)
    string(REPLACE "|" ";" entry "${entry}")
    list(GET entry 0 check)
    list(GET entry 1 name)
    add_test(NAME MaterialLayout.${name}
        COMMAND ${CMAKE_COMMAND}
            -DCHECK=${check}
            -DNGEN_GRAPHICS_CMAKE_DIRECTORY=${NGEN_GRAPHICS_CMAKE_DIRECTORY}
            # The renderer's own include folders and those of every library it links.
            "-DNGEN_INCLUDE_DIRECTORIES=$<TARGET_PROPERTY:ngen_renderer,INTERFACE_INCLUDE_DIRECTORIES>"
            -DWORK_DIR=${CMAKE_CURRENT_BINARY_DIR}/material_layout/${check}
            -DGENERATOR=${CMAKE_GENERATOR}
            -DPLATFORM=${CMAKE_GENERATOR_PLATFORM}
            -DTOOLSET=${CMAKE_GENERATOR_TOOLSET}
            -DGENERATOR_INSTANCE=${CMAKE_GENERATOR_INSTANCE}
            -DMAKE_PROGRAM=${CMAKE_MAKE_PROGRAM}
            -DCXX_COMPILER=${CMAKE_CXX_COMPILER}
            -DCONFIG=$<CONFIG>
            -DSLANGC=${SLANGC_EXECUTABLE}
            -P ${CMAKE_CURRENT_SOURCE_DIR}/material_layout.cmake
    )
endforeach()
add_test(NAME MaterialBuild.SlangModuleWithoutOutputOrWithExtraArgumentStopsConfigureWithUsage
    COMMAND ${CMAKE_COMMAND}
        -DWORK_DIR=${CMAKE_CURRENT_BINARY_DIR}/module_usage
        -DSLANGC=${SLANGC_EXECUTABLE}
        -P ${CMAKE_CURRENT_SOURCE_DIR}/module_usage.cmake
)
add_test(NAME MaterialBuild.AvailableToAProjectThatAddsNgenWithAddSubdirectory
    COMMAND ${CMAKE_COMMAND}
        -DNGEN_SOURCE_DIR=${NGEN_ROOT_DIRECTORY}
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

# lighting.slang and a test surface compiled to modules, then linked into a fragment shader.
set(TEST_LIT_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR}/shaders/lighting)
set(TEST_LIT_OUTPUT ${TEST_LIT_DIRECTORY}/test_lit.spv)
# The sources and the import folder are given relative to this folder, as the helper resolves them.
set(LIGHTING_IMPORT_PATH ../shaders/lighting)
ngen_compile_slang_module(../shaders/lighting/lighting.slang OUTPUT ${TEST_LIT_DIRECTORY}/lighting.slang-module
                          IMPORT_PATH ${LIGHTING_IMPORT_PATH})
ngen_compile_slang_module(shaders/lighting/test_lit.slang OUTPUT ${TEST_LIT_DIRECTORY}/test_lit.slang-module
                          IMPORT_PATH ${LIGHTING_IMPORT_PATH})
add_custom_command(
    OUTPUT  ${TEST_LIT_OUTPUT}
    # The import path comes ahead of the modules, as ngen_compile_material's link gives it.
    COMMAND ${SLANGC_EXECUTABLE} -I ${CMAKE_CURRENT_SOURCE_DIR}/${LIGHTING_IMPORT_PATH}
            ${TEST_LIT_DIRECTORY}/lighting.slang-module
            ${TEST_LIT_DIRECTORY}/test_lit.slang-module
            -target spirv -profile spirv_1_3 -fvk-use-entrypoint-name -entry fragmentMain -stage fragment
            -o ${TEST_LIT_OUTPUT}
    DEPENDS ${TEST_LIT_DIRECTORY}/lighting.slang-module ${TEST_LIT_DIRECTORY}/test_lit.slang-module
    COMMENT "Linking test_lit.spv"
    VERBATIM
)
add_custom_target(ngen_renderer_test_lighting DEPENDS ${TEST_LIT_OUTPUT})
add_dependencies(ngen_renderer_tests ngen_renderer_test_lighting)

# The linked fragment shader is valid SPIR-V for Vulkan 1.1 and declares binding 1 of set 0 (the pool), and no other
# binding.
add_test(NAME LightingBuild.FragmentShaderIsValidSpirvForVulkan11
    COMMAND ${SPIRV_VAL_EXECUTABLE} --target-env vulkan1.1 ${TEST_LIT_OUTPUT})
add_test(NAME LightingBuild.FragmentShaderDeclaresOnlyBinding1OfSet0
    COMMAND ${CMAKE_COMMAND} -DSPIRV_DIS=${SPIRV_DIS_EXECUTABLE} -DSPIRV=${TEST_LIT_OUTPUT}
            -P ${CMAKE_CURRENT_SOURCE_DIR}/lighting_bindings.cmake)
