// Spec: rhi, rhi-vulkan, rhi-vulkan-rendering. Behaviour changes go through them.
// What multisampling and alpha-to-coverage leave in the image a pass renders to.
#include "offscreen_test.h"
#include "test_support.h"

#include <gtest/gtest.h>

#include <cstddef>
#include <vector>

using namespace ngen::rhi;
using namespace ngen::rhi::vulkan;
using test_support::Pixel;
using test_support::VulkanDeviceOffscreenTest;

namespace
{
    // A pipeline drawing white with an alpha of a half, blending off.
    [[nodiscard]] PipelineHandle makeCoveragePipeline(VulkanDeviceOffscreenTest &test, const bool alphaToCoverage)
    {
        const std::vector<std::byte> code = test_support::loadTestShader("test_coverage");
        EXPECT_FALSE(code.empty()) << "the coverage shader: " << test_support::testShaderPath("test_coverage");
        GraphicsPipelineDescription description = test_support::testPipelineDescription(test.makeShader(code));
        description.alphaToCoverage = alphaToCoverage;
        return test.makePipeline(description);
    }
} // namespace

// White with an alpha of a half covers half of each pixel's four samples, so the image resolved from them is halfway
// between it and the black behind. Which samples an alpha covers is the GPU's to choose, so the mean is allowed a
// sample either way.
TEST_F(VulkanDeviceOffscreenTest, WithAlphaToCoverageTheFragmentCoversItsAlphasShareOfThePixelsSamples)
{
    ASSERT_NO_FATAL_FAILURE(create(4));
    const PipelineHandle pipeline = makeCoveragePipeline(*this, true);
    const std::vector<Pixel> pixels = render([&](CommandList &commands) { drawOverBlack(commands, pipeline); });
    EXPECT_GT(meanRed(pixels), 0.2);
    EXPECT_LT(meanRed(pixels), 0.8);
}

TEST_F(VulkanDeviceOffscreenTest, WithoutAlphaToCoverageTheFragmentCoversEverySample)
{
    ASSERT_NO_FATAL_FAILURE(create(4));
    const PipelineHandle pipeline = makeCoveragePipeline(*this, false);
    const std::vector<Pixel> pixels = render([&](CommandList &commands) { drawOverBlack(commands, pipeline); });
    EXPECT_EQ(meanRed(pixels), 1.0);
}

TEST_F(VulkanDeviceOffscreenTest, WithOneSampleAlphaToCoverageHasNoEffect)
{
    ASSERT_NO_FATAL_FAILURE(create(1));
    const PipelineHandle covered = makeCoveragePipeline(*this, true);
    const PipelineHandle plain = makeCoveragePipeline(*this, false);
    const std::vector<Pixel> pixels = render([&](CommandList &commands) { drawOverBlack(commands, covered); });
    EXPECT_EQ(meanRed(pixels), 1.0);
    EXPECT_EQ(pixels, render([&](CommandList &commands) { drawOverBlack(commands, plain); }));
}

// A Load pass that draws nothing keeps the samples the pass before it stored, and resolves them again.
TEST_F(VulkanDeviceOffscreenTest, AMultisampledLoadPassKeepsWhatThePassBeforeItStored)
{
    ASSERT_NO_FATAL_FAILURE(create(4));
    const PipelineHandle pipeline = makeCoveragePipeline(*this, true);
    const std::vector<Pixel> onePass = render([&](CommandList &commands) { drawOverBlack(commands, pipeline); });
    const std::vector<Pixel> twoPasses = render([&](CommandList &commands) {
        drawOverBlack(commands, pipeline);
        commands.beginRendering(ColorTarget{LoadOp::Load, StoreOp::Store});
        commands.endRendering();
    });
    EXPECT_GT(meanRed(onePass), 0.2);
    EXPECT_EQ(twoPasses, onePass);
}
