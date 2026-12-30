add_executable(ngen_material_reload_tests
    enable_material_reload_tests.cpp
    material_compiler_tests.cpp
    material_reloader_tests.cpp
    vulkan_material_reloader_tests.cpp
)
# material_compiler_tests.cpp tests an internal type, so it sees the sources' headers.
target_include_directories(ngen_material_reload_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../source)
target_link_libraries(ngen_material_reload_tests PRIVATE
    ngen::material_reload
    ngen_renderer_test_support
    ngen_allocation_counter
    GTest::gtest_main
)
# Before gtest_discover_tests, whose build step runs the program.
ngen_copy_slang_runtime(ngen_material_reload_tests)

# The test materials, mostly ngen_renderer's own, built as a game builds its: each test starts from the SPIR-V and the
# layout header the build made, and edits only copies of the sources. <name>|<model>, the name being the source's.
set(TEST_SHADERS ${NGEN_RENDERER_TEST_SHADER_DIRECTORY})
set(TEST_MATERIAL_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR}/materials)
set(testMaterialOutputs)
foreach (entry IN ITEMS
         "${TEST_SHADERS}/materials/unlit_probe|unlit"
         "${TEST_SHADERS}/materials/unlit_probe_swapped|unlit"
         "${TEST_SHADERS}/materials/unlit_textured|unlit"
         "${TEST_SHADERS}/materials/unlit_texture_only|unlit"
         "${TEST_SHADERS}/materials/unlit_helpers|unlit"
         "${TEST_SHADERS}/materials/standard_probe|standard"
         "${TEST_SHADERS}/materials/standard_plain|standard"
         "${TEST_SHADERS}/materials/test_model_material|${TEST_SHADERS}/models/test_model.slang"
         "${TEST_SHADERS}/materials/helped_model_material|${TEST_SHADERS}/models/helped_model.slang"
         "${TEST_SHADERS}/materials/layout_every_kind|unlit"
         "${TEST_SHADERS}/materials/layout_values|unlit"
         "${TEST_SHADERS}/materials/layout_not_a_struct|unlit"
         "${TEST_SHADERS}/materials/layout_pair|unlit"
         "${TEST_SHADERS}/materials/layout_array|unlit"
         "${CMAKE_CURRENT_SOURCE_DIR}/shaders/matrix_rows|unlit")
    string(REPLACE "|" ";" entry "${entry}")
    list(GET entry 0 source)
    list(GET entry 1 model)
    cmake_path(GET source FILENAME name)
    set(spirv ${TEST_MATERIAL_DIRECTORY}/${name}.spv)
    ngen_compile_material(${source}.slang MODEL ${model} OUTPUT ${spirv}
                          LAYOUT_HEADER ${TEST_MATERIAL_DIRECTORY}/${name}_layout.h LAYOUT_NAMESPACE ${name}_layout)
    list(APPEND testMaterialOutputs ${spirv})
endforeach()
# A helper's compiled module, which a test puts beside an edited copy of its source.
set(TEST_STALE_MODULE ${TEST_MATERIAL_DIRECTORY}/curve.slang-module)
ngen_compile_slang_module(${TEST_SHADERS}/materials/helpers/curve.slang OUTPUT ${TEST_STALE_MODULE})
add_custom_target(ngen_material_reload_test_materials DEPENDS ${testMaterialOutputs} ${TEST_STALE_MODULE})
add_dependencies(ngen_material_reload_tests ngen_material_reload_test_materials)
target_include_directories(ngen_material_reload_tests PRIVATE ${TEST_MATERIAL_DIRECTORY})

find_program(SPIRV_VAL_EXECUTABLE spirv-val HINTS "$ENV{VULKAN_SDK}/Bin" "$ENV{VULKAN_SDK}/bin" REQUIRED)
target_compile_definitions(ngen_material_reload_tests PRIVATE
    NGEN_TEST_SHADER_DIRECTORY="${TEST_SHADERS}"
    NGEN_TEST_MATERIAL_DIRECTORY="${TEST_MATERIAL_DIRECTORY}"
    NGEN_TEST_PROJECT_ROOT="${CMAKE_SOURCE_DIR}"
    NGEN_TEST_STALE_MODULE_PATH="${TEST_STALE_MODULE}"
    NGEN_TEST_MATERIAL_SHADER_DIRECTORY="${NGEN_MATERIAL_SHADER_DIRECTORY}"
    NGEN_TEST_LIGHTING_SHADER_DIRECTORY="${NGEN_LIGHTING_SHADER_DIRECTORY}"
    NGEN_TEST_SPIRV_VAL="${SPIRV_VAL_EXECUTABLE}"
)

include(GoogleTest)
# Tests on a real Vulkan device carry the gpu label.
gtest_discover_tests(ngen_material_reload_tests
    TEST_FILTER "Vulkan*"
    PROPERTIES LABELS gpu
)
gtest_discover_tests(ngen_material_reload_tests
    TEST_FILTER "-Vulkan*"
)

add_test(NAME MaterialReloadBuild.NoLayoutHeaderHoldsTheFolderNgenIsIn
    COMMAND ${CMAKE_COMMAND}
        -DPROJECT_ROOT=${CMAKE_SOURCE_DIR}
        -DBUILD_DIR=${CMAKE_BINARY_DIR}
        -P ${CMAKE_CURRENT_SOURCE_DIR}/layout_header_paths.cmake
)
add_test(NAME MaterialReloadBuild.AnSdkWithoutSlangStopsConfigureNamingTheOptionAndWhatIsMissing
    COMMAND ${CMAKE_COMMAND}
        -DWORK_DIR=${CMAKE_CURRENT_BINARY_DIR}/missing_slang
        -P ${CMAKE_CURRENT_SOURCE_DIR}/missing_slang.cmake
)
add_test(NAME MaterialReloadBuild.AProjectThatAddsNgenCopiesSlangsLibrariesBesideItsProgram
    COMMAND ${CMAKE_COMMAND}
        -DNGEN_SOURCE_DIR=${NGEN_ROOT_DIRECTORY}
        -DCHILD_PROJECT_SCRIPT=${NGEN_TEST_CHILD_PROJECT_SCRIPT}
        -DSDL3_STUB_DIRECTORY=${NGEN_TEST_SDL3_STUB_DIRECTORY}
        -DWORK_DIR=${CMAKE_CURRENT_BINARY_DIR}/reload_parent
        -DGENERATOR=${CMAKE_GENERATOR}
        -DPLATFORM=${CMAKE_GENERATOR_PLATFORM}
        -DTOOLSET=${CMAKE_GENERATOR_TOOLSET}
        -DGENERATOR_INSTANCE=${CMAKE_GENERATOR_INSTANCE}
        -DMAKE_PROGRAM=${CMAKE_MAKE_PROGRAM}
        -DCXX_COMPILER=${CMAKE_CXX_COMPILER}
        -DCONFIG=$<CONFIG>
        -DVMA_SOURCE_DIR=${vulkanmemoryallocator_SOURCE_DIR}
        -DSLANGC=${SLANGC_EXECUTABLE}
        -P ${CMAKE_CURRENT_SOURCE_DIR}/reload_parent.cmake
)
get_property(multiConfig GLOBAL PROPERTY GENERATOR_IS_MULTI_CONFIG)
add_test(NAME MaterialReloadBuild.AProgramThatUsesMaterialReloadHasItInEveryConfigurationThatDoesNotShip
    COMMAND ${CMAKE_COMMAND}
        -DNGEN_SOURCE_DIR=${NGEN_ROOT_DIRECTORY}
        -DCHILD_PROJECT_SCRIPT=${NGEN_TEST_CHILD_PROJECT_SCRIPT}
        -DSDL3_STUB_DIRECTORY=${NGEN_TEST_SDL3_STUB_DIRECTORY}
        -DWORK_DIR=${CMAKE_CURRENT_BINARY_DIR}/use_reload
        -DGENERATOR=${CMAKE_GENERATOR}
        -DPLATFORM=${CMAKE_GENERATOR_PLATFORM}
        -DTOOLSET=${CMAKE_GENERATOR_TOOLSET}
        -DGENERATOR_INSTANCE=${CMAKE_GENERATOR_INSTANCE}
        -DMAKE_PROGRAM=${CMAKE_MAKE_PROGRAM}
        -DCXX_COMPILER=${CMAKE_CXX_COMPILER}
        -DMULTI_CONFIG=$<BOOL:${multiConfig}>
        -DVMA_SOURCE_DIR=${vulkanmemoryallocator_SOURCE_DIR}
        -DSLANGC=${SLANGC_EXECUTABLE}
        -P ${CMAKE_CURRENT_SOURCE_DIR}/use_reload.cmake
)
