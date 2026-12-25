// Spec: rhi-descriptions, rhi-vulkan, rhi-vulkan-rendering. Behaviour changes go through them.
// What a pipeline's specialization constants and blend mode leave in the image it draws to, and what binding one says.
#include "offscreen_test.h"
#include "test_support.h"

#include <gtest/gtest.h>

#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <vector>

using namespace ngen::rhi;
using namespace ngen::rhi::vulkan;
using test_support::Color;
using test_support::expectColor;
using test_support::Pixel;
using test_support::VulkanDeviceOffscreenTest;

namespace
{
    // The constants shader's ids.
    constexpr uint32_t kShade = 0;
    constexpr uint32_t kAlpha = 1;
    constexpr uint32_t kInvert = 2;

    // The test pipeline of the constants shader, with no constants given.
    [[nodiscard]] GraphicsPipelineDescription constantsDescription(VulkanDeviceOffscreenTest &test)
    {
        const std::vector<std::byte> code = test_support::loadConstantsShader();
        EXPECT_FALSE(code.empty()) << "the constants shader: " << NGEN_TEST_CONSTANTS_SHADER_PATH;
        return test_support::testPipelineDescription(test.makeShader(code));
    }
} // namespace

TEST_F(VulkanDeviceOffscreenTest, EachStagesConstantsReachItAndThoseLeftOutKeepTheShadersDefaults)
{
    ASSERT_NO_FATAL_FAILURE(create(1));
    const GraphicsPipelineDescription base = constantsDescription(*this);
    const uint32_t half = std::bit_cast<uint32_t>(0.5f);

    struct Case
    {
        const char *name;
        std::vector<ShaderConstant> vertex;
        std::vector<ShaderConstant> fragment;
        Color want;
    };
    const std::vector<Case> cases = {
        {"none given", {}, {}, {0.25, 0.25, 0.25, 1.0}},
        {"all the fragment's given", {}, {{kShade, 3}, {kAlpha, half}, {kInvert, 1}}, {0.25, 0.25, 0.25, 0.5}},
        {"only invert given", {}, {{kInvert, 1}}, {0.75, 0.25, 0.75, 1.0}},
        {"only the shade given", {}, {{kShade, 3}}, {0.75, 0.25, 0.75, 1.0}},
        {"an undeclared id added", {}, {{kShade, 3}, {99, 1}}, {0.75, 0.25, 0.75, 1.0}},
        {"the vertex's given", {{kShade, 2}}, {}, {0.25, 0.5, 0.25, 1.0}},
        {"the same id in both stages", {{kShade, 2}}, {{kShade, 3}}, {0.75, 0.5, 0.75, 1.0}},
    };
    for (const Case &current : cases)
    {
        SCOPED_TRACE(current.name);
        GraphicsPipelineDescription description = base;
        description.vertex.constants = current.vertex;
        description.fragment.constants = current.fragment;
        const PipelineHandle pipeline = makePipeline(description);
        const std::vector<Pixel> pixels = render([&](CommandList &commands) { drawOverBlack(commands, pipeline); });
        expectColor(pixels, current.want, 1);
    }
}

// The fragment is 0.25 with an alpha of a half, over a clear of 0.5 with an alpha of 0.5.
TEST_F(VulkanDeviceOffscreenTest, APipelineBlendsByItsBlendMode)
{
    ASSERT_NO_FATAL_FAILURE(create(1));
    GraphicsPipelineDescription description = constantsDescription(*this);
    description.fragment.constants = {{kShade, 1}, {kAlpha, std::bit_cast<uint32_t>(0.5f)}};

    struct Case
    {
        const char *name;
        BlendMode blend;
        Color want;
    };
    const std::array<Case, 5> cases = {{
        {"Opaque", BlendMode::Opaque, {0.25, 0.25, 0.25, 0.5}},
        {"Alpha", BlendMode::Alpha, {0.375, 0.375, 0.375, 0.75}},
        {"Premultiplied", BlendMode::Premultiplied, {0.5, 0.5, 0.5, 0.75}},
        {"Additive", BlendMode::Additive, {0.75, 0.75, 0.75, 0.5}},
        {"Multiply", BlendMode::Multiply, {0.125, 0.125, 0.125, 0.5}},
    }};
    for (const Case &current : cases)
    {
        SCOPED_TRACE(current.name);
        description.blend = current.blend;
        const PipelineHandle pipeline = makePipeline(description);
        const std::vector<Pixel> pixels =
            render([&](CommandList &commands) { drawOver(commands, pipeline, {0.5f, 0.5f, 0.5f, 0.5f}); });
        expectColor(pixels, current.want, 2);
    }
}

// Two groups over two ranges of one buffer, each drawn into its own half of the image.
TEST_F(VulkanDeviceOffscreenTest, EachBindGroupOverARangeOfABufferReadsThatRange)
{
    ASSERT_NO_FATAL_FAILURE(create(1));
    const std::vector<std::byte> code = test_support::loadUniformColorShader();
    ASSERT_FALSE(code.empty()) << "the uniform colour shader: " << NGEN_TEST_UNIFORM_COLOR_SHADER_PATH;
    GraphicsPipelineDescription description = test_support::testPipelineDescription(makeShader(code));
    const BindGroupLayout layout = test_support::texturedFrameLayout();
    description.groups[static_cast<uint32_t>(BindingSlot::Frame)] = layout;
    const PipelineHandle pipeline = makePipeline(description);

    const std::array<float, 4> leftColor = {0.75f, 0.25f, 0.0f, 1.0f};
    const std::array<float, 4> rightColor = {0.0f, 0.5f, 1.0f, 1.0f};
    const uint64_t second = device().bufferOffsetAlignment();
    const BufferHandle colors = device().createBuffer({second + sizeof(rightColor), BufferUsage::Uniform}).value();
    ASSERT_TRUE(device().writeBuffer(colors, 0, std::as_bytes(std::span(leftColor))).has_value());
    ASSERT_TRUE(device().writeBuffer(colors, second, std::as_bytes(std::span(rightColor))).has_value());
    const auto group = [&](const uint64_t offset) {
        return device()
            .createBindGroup(BindGroupDescription{layout, {{0, BufferRange{colors, offset, sizeof(leftColor)}}}})
            .value();
    };
    const BindGroupHandle left = group(0);
    const BindGroupHandle right = group(second);

    constexpr uint32_t kHalf = test_support::kExtent.width / 2;
    const std::vector<Pixel> pixels = render([&](CommandList &commands) {
        commands.beginRendering(ColorTarget{});
        commands.bindPipeline(pipeline);
        commands.bindVertexBuffer(0, fullImageVertices());
        commands.setScissor(0, 0, kHalf, test_support::kExtent.height);
        commands.bindGroup(BindingSlot::Frame, left);
        commands.draw(3);
        commands.setScissor(kHalf, 0, kHalf, test_support::kExtent.height);
        commands.bindGroup(BindingSlot::Frame, right);
        commands.draw(3);
        commands.endRendering();
    });

    std::vector<Pixel> leftPixels;
    std::vector<Pixel> rightPixels;
    for (size_t i = 0; i < pixels.size(); ++i)
    {
        (i % test_support::kExtent.width < kHalf ? leftPixels : rightPixels).push_back(pixels[i]);
    }
    expectColor(leftPixels, {0.75, 0.25, 0.0, 1.0}, 2);
    expectColor(rightPixels, {0.0, 0.5, 1.0, 1.0}, 2);
}

// With no swap chain the pipeline is made for B8G8R8A8_UNORM, so drawing into an image of another format stands in for
// a swap chain whose format changed: binding it there makes a variant, once. The colour drawn is grey, so the
// image's byte order doesn't matter.
TEST_F(VulkanDeviceOffscreenTest, BindingAPipelineNotMadeForTheFramesFormatWarnsOnce)
{
    ASSERT_NO_FATAL_FAILURE(create(1, VK_FORMAT_R8G8B8A8_UNORM));
    const PipelineHandle pipeline = makePipeline(constantsDescription(*this));
    EXPECT_EQ(log().problems(), "");
    const auto draw = [&](CommandList &commands) { drawOverBlack(commands, pipeline); };

    expectColor(render(draw), {0.25, 0.25, 0.25, 1.0}, 1);
    EXPECT_EQ(log().problems(), "[warning] bindPipeline: made a pipeline while recording, because it was not made for "
                                "the swap chain's format\n");
    log().clear();

    expectColor(render(draw), {0.25, 0.25, 0.25, 1.0}, 1);
    EXPECT_EQ(log().problems(), "");
}
