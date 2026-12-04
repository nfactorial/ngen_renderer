add_executable(ngen_renderer_tests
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

# The gpu test's own Slang module: a vertex shader that reads the renderer's Frame group.
set(TEST_FRAME_SHADER_OUTPUT ${CMAKE_CURRENT_BINARY_DIR}/shaders/test_frame.spv)
ngen_compile_slang(${CMAKE_CURRENT_SOURCE_DIR}/shaders/test_frame.slang ${TEST_FRAME_SHADER_OUTPUT})
add_custom_target(ngen_renderer_test_shaders DEPENDS ${TEST_FRAME_SHADER_OUTPUT})
add_dependencies(ngen_renderer_tests ngen_renderer_test_shaders)
target_compile_definitions(ngen_renderer_tests PRIVATE NGEN_TEST_FRAME_SHADER_PATH="${TEST_FRAME_SHADER_OUTPUT}")

include(GoogleTest)
# Tests on a real Vulkan device carry the gpu label.
gtest_discover_tests(ngen_renderer_tests
    TEST_FILTER "VulkanRenderer*"
    PROPERTIES LABELS gpu
)
gtest_discover_tests(ngen_renderer_tests
    TEST_FILTER "-VulkanRenderer*"
)
