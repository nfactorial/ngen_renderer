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

include(GoogleTest)
# Tests on a real Vulkan device carry the gpu label.
gtest_discover_tests(ngen_renderer_tests
    TEST_FILTER "VulkanRenderer*"
    PROPERTIES LABELS gpu
)
gtest_discover_tests(ngen_renderer_tests
    TEST_FILTER "-VulkanRenderer*"
)
