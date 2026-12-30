# Spec: rhi-vulkan. Behaviour changes go through it.

# The backend's internal headers and its tests' own (the offscreen fixture, the SPIR-V loader), for its tests and those of
# the libraries built on it. A test program that links it names none of these folders itself.
add_library(ngen_rhi_vulkan_test_support INTERFACE)
target_include_directories(ngen_rhi_vulkan_test_support INTERFACE
    ${CMAKE_CURRENT_SOURCE_DIR}
    ${CMAKE_CURRENT_SOURCE_DIR}/../source
)
target_link_libraries(ngen_rhi_vulkan_test_support INTERFACE
    ngen::rhi_vulkan
    Vulkan::Vulkan
    GPUOpen::VulkanMemoryAllocator
    GTest::gtest
)

add_executable(ngen_rhi_vulkan_tests
    choice_tests.cpp
    image_tests.cpp
    multisample_tests.cpp
    pipeline_cache_tests.cpp
    pipeline_state_tests.cpp
    smoke_tests.cpp
    test_support_tests.cpp
    texture_dimension_tests.cpp
    texture_tests.cpp
    window_tests.cpp
)

# Only the tests use SdlWindow (ngen_platform_sdl); the library does not.
target_link_libraries(ngen_rhi_vulkan_tests PRIVATE
    ngen_rhi_vulkan_test_support
    ngen::platform_sdl
    GTest::gtest_main
)

# The tests' own Slang modules.
set(TEST_SHADER_OUTPUTS)
foreach(TEST_SHADER test_triangle test_textured test_coverage test_constants test_uniform_color
        test_bind_kinds test_storage_array test_scaled test_sample_image
        test_sample_1d test_sample_1d_array test_sample_2d test_sample_2d_array test_sample_3d test_sample_cube
        test_sample_cube_array)
    set(TEST_SHADER_OUTPUT ${CMAKE_CURRENT_BINARY_DIR}/shaders/${TEST_SHADER}.spv)
    ngen_compile_slang(${CMAKE_CURRENT_SOURCE_DIR}/shaders/${TEST_SHADER}.slang ${TEST_SHADER_OUTPUT})
    list(APPEND TEST_SHADER_OUTPUTS ${TEST_SHADER_OUTPUT})
endforeach()
# A module with two fragment entries, neither of them fragmentMain.
set(TEST_SHADER_OUTPUT ${CMAKE_CURRENT_BINARY_DIR}/shaders/test_fragment_entries.spv)
ngen_compile_slang(${CMAKE_CURRENT_SOURCE_DIR}/shaders/test_fragment_entries.slang ${TEST_SHADER_OUTPUT}
    FRAGMENT_ENTRIES fragmentOrange fragmentBlue)
list(APPEND TEST_SHADER_OUTPUTS ${TEST_SHADER_OUTPUT})
add_custom_target(ngen_rhi_vulkan_test_shaders DEPENDS ${TEST_SHADER_OUTPUTS})
add_dependencies(ngen_rhi_vulkan_tests ngen_rhi_vulkan_test_shaders)

# The tests find the compiled shaders, each by its name, in this folder.
target_compile_definitions(ngen_rhi_vulkan_tests PRIVATE
    NGEN_TEST_SHADER_DIRECTORY="${CMAKE_CURRENT_BINARY_DIR}/shaders"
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
