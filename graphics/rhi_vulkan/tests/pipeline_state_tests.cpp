// Spec: rhi-descriptions, rhi-vulkan, rhi-vulkan-rendering, example. Behaviour changes go through them.
// What a pipeline's fragment entry, specialization constants and blend mode leave in the image it draws to, and what binding one says.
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
        const std::vector<std::byte> code = test_support::loadTestShader("test_constants");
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

// Both pipelines are over one shader, so only the fragment entry each names tells them apart.
TEST_F(VulkanDeviceOffscreenTest, APipelineDrawsWithTheFragmentEntryItNamesOfAModuleWithSeveral)
{
    ASSERT_NO_FATAL_FAILURE(create(1));
    const std::vector<std::byte> code = test_support::loadTestShader("test_fragment_entries");
    GraphicsPipelineDescription description = test_support::testPipelineDescription(makeShader(code));

    struct Case
    {
        const char *entryPoint;
        Color want;
    };
    const std::array<Case, 2> cases = {{
        {"fragmentOrange", {1.0, 0.5, 0.0, 1.0}},
        {"fragmentBlue", {0.0, 0.0, 1.0, 1.0}},
    }};
    for (const Case &current : cases)
    {
        SCOPED_TRACE(current.entryPoint);
        description.fragment.entryPoint = current.entryPoint;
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
    const std::vector<std::byte> code = test_support::loadTestShader("test_uniform_color");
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

// Each resource holds a colour of its own, so the sum drawn shows every one of them was read, and which texture of
// the array. The texel buffer holds bytes, so reading it converts them from its format.
TEST_F(VulkanDeviceOffscreenTest, AGroupOfEveryKindAndAnArrayOfTexturesDrawsTheSumOfWhatItHolds)
{
    ASSERT_NO_FATAL_FAILURE(create(1));
    const std::vector<std::byte> code = test_support::loadTestShader("test_bind_kinds");
    GraphicsPipelineDescription description = test_support::testPipelineDescription(makeShader(code));
    const BindGroupLayout layout{{{0, BindingKind::UniformBuffer},
                                  {1, BindingKind::StorageBuffer},
                                  {2, BindingKind::TexelBuffer},
                                  {3, BindingKind::SampledTexture, 3},
                                  {4, BindingKind::Sampler}}};
    description.groups[static_cast<uint32_t>(BindingSlot::Frame)] = layout;
    description.pushConstantSize = sizeof(uint32_t);
    const PipelineHandle pipeline = makePipeline(description);

    const auto buffer = [&](const BufferUsage usage, const auto &contents) {
        const BufferHandle made = device().createBuffer({sizeof(contents), usage}).value();
        EXPECT_TRUE(device().writeBuffer(made, 0, std::as_bytes(std::span(contents))).has_value());
        return made;
    };
    const std::array<float, 4> uniformColor = {0.25f, 0.0f, 0.0f, 0.25f};
    const std::array<float, 4> storageColor = {0.0f, 0.25f, 0.0f, 0.25f};
    const std::array<uint8_t, 4> texelColor = {0, 0, 64, 64};
    std::vector<BindGroupEntry> entries = {
        {0, buffer(BufferUsage::Uniform, uniformColor)},
        {1, buffer(BufferUsage::Storage, storageColor)},
        {2, TexelBuffer{{buffer(BufferUsage::Texel, texelColor), 0, sizeof(texelColor)}, TexelFormat::R8G8B8A8Unorm}},
        {4, device().createSampler({}).value()}};
    const std::array<std::array<uint8_t, 4>, 3> textureColors = {{{64, 0, 0, 64}, {0, 64, 0, 64}, {0, 0, 64, 64}}};
    for (uint32_t element = 0; element < textureColors.size(); ++element)
    {
        const TextureHandle texture = device().createTexture({1, 1}).value();
        ASSERT_TRUE(device().writeTexture(texture, std::as_bytes(std::span(textureColors[element]))).has_value());
        entries.push_back({3, texture, element});
    }
    const auto group = device().createBindGroup(BindGroupDescription{layout, entries});
    ASSERT_TRUE(group.has_value()) << group.error().message;

    const std::array<Color, 3> wants = {{{0.5, 0.25, 0.25, 1.0}, {0.25, 0.5, 0.25, 1.0}, {0.25, 0.25, 0.5, 1.0}}};
    for (uint32_t element = 0; element < wants.size(); ++element)
    {
        SCOPED_TRACE(element);
        const std::vector<Pixel> pixels = render([&](CommandList &commands) {
            drawWithGroup(commands, pipeline, *group, std::as_bytes(std::span(&element, 1)));
        });
        expectColor(pixels, wants[element], 2);
    }
}

TEST_F(VulkanDeviceOffscreenTest, AShaderPicksAStorageBufferOfAnArrayByAPushConstant)
{
    ASSERT_NO_FATAL_FAILURE(create(1));
    const std::vector<std::byte> code = test_support::loadTestShader("test_storage_array");
    GraphicsPipelineDescription description = test_support::testPipelineDescription(makeShader(code));
    const BindGroupLayout layout{{{0, BindingKind::StorageBuffer, 2}}};
    description.groups[static_cast<uint32_t>(BindingSlot::Frame)] = layout;
    description.pushConstantSize = sizeof(uint32_t);
    const PipelineHandle pipeline = makePipeline(description);

    const std::array<std::array<float, 4>, 2> colors = {{{0.75f, 0.25f, 0.0f, 1.0f}, {0.0f, 0.5f, 1.0f, 1.0f}}};
    std::vector<BindGroupEntry> entries;
    for (uint32_t element = 0; element < colors.size(); ++element)
    {
        const BufferHandle buffer = device().createBuffer({sizeof(colors[element]), BufferUsage::Storage}).value();
        ASSERT_TRUE(device().writeBuffer(buffer, 0, std::as_bytes(std::span(colors[element]))).has_value());
        entries.push_back({0, buffer, element});
    }
    const auto group = device().createBindGroup(BindGroupDescription{layout, entries});
    ASSERT_TRUE(group.has_value()) << group.error().message;

    const std::array<Color, 2> wants = {{{0.75, 0.25, 0.0, 1.0}, {0.0, 0.5, 1.0, 1.0}}};
    for (uint32_t element = 0; element < wants.size(); ++element)
    {
        SCOPED_TRACE(element);
        const std::vector<Pixel> pixels = render([&](CommandList &commands) {
            drawWithGroup(commands, pipeline, *group, std::as_bytes(std::span(&element, 1)));
        });
        expectColor(pixels, wants[element], 2);
    }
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

// A pipeline made for the swap chain and for textures draws in a swap chain pass, whose attachments have the device's
// sample count, with the variant createPipeline made: binding it warns of none.
TEST_F(VulkanDeviceOffscreenTest, APipelineMadeForTheSwapChainAndTexturesDrawsToTheSwapChain)
{
    ASSERT_NO_FATAL_FAILURE(create(4));
    GraphicsPipelineDescription description = constantsDescription(*this);
    description.targets = {TextureTarget{TextureFormat::R16G16B16A16Float}, SwapChainTarget{},
                           TextureTarget{TextureFormat::R16G16B16A16Float, 4}};
    const PipelineHandle pipeline = makePipeline(description);
    expectColor(render([&](CommandList &commands) { drawOverBlack(commands, pipeline); }), {0.25, 0.25, 0.25, 1.0}, 1);
    EXPECT_EQ(log().problems(), "");
}

// In a pass that draws to the swap chain, a pipeline made only for textures is refused, whether or not it has a variant
// that would fit, and none is made for it. Nothing it draws reaches the image.
TEST_F(VulkanDeviceOffscreenTest, BindingAPipelineNotMadeForTheSwapChainIsRefusedAndMakesNoVariant)
{
    constexpr AttachmentKind swapChain{VK_FORMAT_R8G8B8A8_UNORM, 1};
    ASSERT_NO_FATAL_FAILURE(create(1, swapChain.format));
    const PipelineHandle bound = makePipeline(constantsDescription(*this));
    (void)render([&](CommandList &commands) { drawOverBlack(commands, bound); }); // makes its variant
    log().clear();

    struct Case
    {
        const char *name;
        TextureTarget target;
        bool fits;
    };
    const std::array<Case, 2> cases = {{{"another format", {TextureFormat::R16G16B16A16Float}, false},
                                        {"the swap chain's format", {TextureFormat::R8G8B8A8Unorm}, true}}};
    for (const Case &current : cases)
    {
        SCOPED_TRACE(current.name);
        GraphicsPipelineDescription description = constantsDescription(*this);
        description.targets = {current.target};
        const PipelineHandle pipeline = makePipeline(description);
        ASSERT_EQ(hasVariant(pipeline, swapChain), current.fits);

        const std::vector<Pixel> pixels = render([&](CommandList &commands) {
            commands.beginRendering(ColorTarget{});
            commands.bindVertexBuffer(0, fullImageVertices());
            commands.bindPipeline(bound); // which the refused one replaces
            commands.bindPipeline(pipeline);
            commands.draw(3);
            commands.endRendering();
        });
        expectColor(pixels, {0.0, 0.0, 0.0, 1.0}, 0);
        EXPECT_EQ(log().problems(), "[error] bindPipeline: the pass draws to SwapChainTarget, which is not one of the "
                                    "pipeline's targets\n"
                                    "[error] draw: the pass draws to SwapChainTarget, which is not one of the "
                                    "pipeline's targets\n");
        EXPECT_EQ(hasVariant(pipeline, swapChain), current.fits);
        log().clear();
    }
}
