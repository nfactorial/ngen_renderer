// Spec: rhi-vulkan. Behaviour changes go through it.
#pragma once

#include "message_log.h"
#include "spirv_file.h"

#include <ngen/rhi/descriptions.h>
#include <ngen/rhi/handle.h>

#include <cstddef>
#include <cstdint>
#include <vector>

namespace ngen::rhi::vulkan::test_support
{
    // The SPIR-V the build compiles from tests/shaders/test_triangle.slang; empty if the file is missing.
    inline std::vector<std::byte> loadTestShader()
    {
        return loadSpirv(NGEN_TEST_SHADER_PATH);
    }

    // The SPIR-V the build compiles from tests/shaders/test_textured.slang; empty if the file is missing.
    inline std::vector<std::byte> loadTexturedShader()
    {
        return loadSpirv(NGEN_TEST_TEXTURED_SHADER_PATH);
    }

    // The SPIR-V the build compiles from tests/shaders/test_coverage.slang; empty if the file is missing.
    inline std::vector<std::byte> loadCoverageShader()
    {
        return loadSpirv(NGEN_TEST_COVERAGE_SHADER_PATH);
    }

    // The SPIR-V the build compiles from tests/shaders/test_constants.slang; empty if the file is missing.
    inline std::vector<std::byte> loadConstantsShader()
    {
        return loadSpirv(NGEN_TEST_CONSTANTS_SHADER_PATH);
    }

    // The SPIR-V the build compiles from tests/shaders/test_uniform_color.slang; empty if the file is missing.
    inline std::vector<std::byte> loadUniformColorShader()
    {
        return loadSpirv(NGEN_TEST_UNIFORM_COLOR_SHADER_PATH);
    }

    // The SPIR-V the build compiles from tests/shaders/test_bind_kinds.slang; empty if the file is missing.
    inline std::vector<std::byte> loadBindKindsShader()
    {
        return loadSpirv(NGEN_TEST_BIND_KINDS_SHADER_PATH);
    }

    // The SPIR-V the build compiles from tests/shaders/test_storage_array.slang; empty if the file is missing.
    inline std::vector<std::byte> loadStorageArrayShader()
    {
        return loadSpirv(NGEN_TEST_STORAGE_ARRAY_SHADER_PATH);
    }

    // A pipeline using both of the test shader's entry points, reading float3 positions from binding 0. The
    // coverage, constants, uniform colour, bind kinds, storage array and test_sample_* shaders have the same inputs.
    inline GraphicsPipelineDescription testPipelineDescription(const ShaderHandle shader)
    {
        GraphicsPipelineDescription description;
        description.vertex = ShaderEntry{shader, "vertexMain"};
        description.fragment = ShaderEntry{shader, "fragmentMain"};
        description.bindings = {VertexBinding{0, 3 * sizeof(float)}};
        description.attributes = {VertexAttribute{0, 0, Format::R32G32B32Float, 0}};
        description.cull = CullMode::None;
        return description;
    }

    // The textured shader's Frame layout: its uniform buffer at binding 0.
    inline BindGroupLayout texturedFrameLayout()
    {
        return BindGroupLayout{{{0, BindingKind::UniformBuffer}}};
    }

    // The textured shader's Material layout: its texture at binding 0 and sampler at binding 1.
    inline BindGroupLayout texturedMaterialLayout()
    {
        return BindGroupLayout{{{0, BindingKind::SampledTexture}, {1, BindingKind::Sampler}}};
    }

    // A pipeline using both of the textured shader's entry points: a triangle strip reading float2 positions and
    // float2 texture coordinates from binding 0, with its Frame and Material layouts and 8 bytes of push constants.
    inline GraphicsPipelineDescription texturedPipelineDescription(const ShaderHandle shader)
    {
        GraphicsPipelineDescription description;
        description.vertex = ShaderEntry{shader, "vertexMain"};
        description.fragment = ShaderEntry{shader, "fragmentMain"};
        description.bindings = {VertexBinding{0, 4 * sizeof(float)}};
        description.attributes = {VertexAttribute{0, 0, Format::R32G32Float, 0},
                                  VertexAttribute{1, 0, Format::R32G32Float, 2 * sizeof(float)}};
        description.topology = Topology::TriangleStrip;
        description.cull = CullMode::None;
        description.groups[static_cast<uint32_t>(BindingSlot::Frame)] = texturedFrameLayout();
        description.groups[static_cast<uint32_t>(BindingSlot::Material)] = texturedMaterialLayout();
        description.pushConstantSize = 8;
        return description;
    }

    // A quad as a triangle strip: four vertices of a float2 position and a float2 texture coordinate, 64 bytes.
    inline std::vector<std::byte> quadVertices()
    {
        const float vertices[] = {-0.5f, -0.5f, 0.0f, 0.0f, 0.5f,  -0.5f, 1.0f, 0.0f,
                                  -0.5f, 0.5f,  0.0f, 1.0f, 0.5f,  0.5f,  1.0f, 1.0f};
        const auto *const bytes = reinterpret_cast<const std::byte *>(vertices);
        return std::vector<std::byte>(bytes, bytes + sizeof(vertices));
    }

    // One triangle: three float3 positions, 36 bytes.
    inline std::vector<std::byte> triangleVertices()
    {
        const float positions[] = {0.0f, -0.5f, 0.0f, 0.5f, 0.5f, 0.0f, -0.5f, 0.5f, 0.0f};
        const auto *const bytes = reinterpret_cast<const std::byte *>(positions);
        return std::vector<std::byte>(bytes, bytes + sizeof(positions));
    }
} // namespace ngen::rhi::vulkan::test_support
