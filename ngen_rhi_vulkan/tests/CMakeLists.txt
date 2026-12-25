add_executable(ngen_rhi_vulkan_tests
    choice_tests.cpp
    multisample_tests.cpp
    pipeline_cache_tests.cpp
    pipeline_state_tests.cpp
    smoke_tests.cpp
    texture_dimension_tests.cpp
    window_tests.cpp
)

# choice_tests.cpp checks the backend's internal selection rules, so it sees the sources' headers.
target_include_directories(ngen_rhi_vulkan_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../source)

# Only the tests use SdlWindow (ngen_platform_sdl); the library does not.
target_link_libraries(ngen_rhi_vulkan_tests PRIVATE
    ngen::rhi_vulkan
    ngen::platform_sdl
    Vulkan::Vulkan
    GPUOpen::VulkanMemoryAllocator
    GTest::gtest_main
)

# The tests' own Slang modules.
set(TEST_SHADER_OUTPUTS)
foreach(TEST_SHADER test_triangle test_textured test_coverage test_constants test_uniform_color
        test_bind_kinds test_storage_array
        test_sample_1d test_sample_1d_array test_sample_2d test_sample_2d_array test_sample_3d test_sample_cube
        test_sample_cube_array)
    set(TEST_SHADER_OUTPUT ${CMAKE_CURRENT_BINARY_DIR}/shaders/${TEST_SHADER}.spv)
    ngen_compile_slang(${CMAKE_CURRENT_SOURCE_DIR}/shaders/${TEST_SHADER}.slang ${TEST_SHADER_OUTPUT})
    list(APPEND TEST_SHADER_OUTPUTS ${TEST_SHADER_OUTPUT})
endforeach()
add_custom_target(ngen_rhi_vulkan_test_shaders DEPENDS ${TEST_SHADER_OUTPUTS})
add_dependencies(ngen_rhi_vulkan_tests ngen_rhi_vulkan_test_shaders)

# The tests find the compiled shaders through these paths.
target_compile_definitions(ngen_rhi_vulkan_tests PRIVATE
    NGEN_TEST_SHADER_DIRECTORY="${CMAKE_CURRENT_BINARY_DIR}/shaders"
    NGEN_TEST_SHADER_PATH="${CMAKE_CURRENT_BINARY_DIR}/shaders/test_triangle.spv"
    NGEN_TEST_TEXTURED_SHADER_PATH="${CMAKE_CURRENT_BINARY_DIR}/shaders/test_textured.spv"
    NGEN_TEST_COVERAGE_SHADER_PATH="${CMAKE_CURRENT_BINARY_DIR}/shaders/test_coverage.spv"
    NGEN_TEST_CONSTANTS_SHADER_PATH="${CMAKE_CURRENT_BINARY_DIR}/shaders/test_constants.spv"
    NGEN_TEST_UNIFORM_COLOR_SHADER_PATH="${CMAKE_CURRENT_BINARY_DIR}/shaders/test_uniform_color.spv"
    NGEN_TEST_BIND_KINDS_SHADER_PATH="${CMAKE_CURRENT_BINARY_DIR}/shaders/test_bind_kinds.spv"
    NGEN_TEST_STORAGE_ARRAY_SHADER_PATH="${CMAKE_CURRENT_BINARY_DIR}/shaders/test_storage_array.spv"
)

include(GoogleTest)

# Tests on a real Vulkan device (the smoke and window tests among them) carry the gpu label.
gtest_discover_tests(ngen_rhi_vulkan_tests
    TEST_FILTER "VulkanDevice*"
    PROPERTIES LABELS gpu
)
gtest_discover_tests(ngen_rhi_vulkan_tests
    TEST_FILTER "-VulkanDevice*"
)
