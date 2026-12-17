// Spec: renderer. Behaviour changes go through it.
#include "renderer_test_fixture.h"

using namespace ngen::renderer;
using namespace ngen::renderer::tests;
using namespace ngen::rhi;

TEST(RendererConfigurationTest, DefaultStagesListShadowOpaqueTransparentPostProcessUiInOrder)
{
    const std::vector<StageDescription> stages = defaultStages();
    ASSERT_EQ(stages.size(), 5u);
    EXPECT_EQ(stages[0].name, "Shadow");
    EXPECT_EQ(stages[1].name, "Opaque");
    EXPECT_EQ(stages[2].name, "Transparent");
    EXPECT_EQ(stages[3].name, "PostProcess");
    EXPECT_EQ(stages[4].name, "UI");
}

TEST(RendererConfigurationTest, DefaultConfigurationIsForwardBlackOnDefaultStagesAndValid)
{
    const RendererConfiguration configuration;
    EXPECT_EQ(configuration.lighting, LightingPath::Forward);
    EXPECT_EQ(configuration.clearColor, (std::array<float, 4>{0, 0, 0, 1}));
    EXPECT_EQ(configuration.stages.size(), 5u);
    EXPECT_TRUE(validate(configuration).has_value());
}

TEST(RendererConfigurationTest, ValidateReturnsInvalidArgumentWhenThereAreNoStages)
{
    RendererConfiguration configuration;
    configuration.stages.clear();
    const auto result = validate(configuration);
    ASSERT_FALSE(result.has_value());
    EXPECT_EQ(result.error().code, ngen::ErrorCode::InvalidArgument);
    EXPECT_TRUE(mentions(result.error(), "no stages")) << result.error().message;
}

TEST(RendererConfigurationTest, ValidateNamesTheStageWhenANameIsUsedTwice)
{
    RendererConfiguration configuration;
    configuration.stages = {{"Opaque"}, {"UI"}, {"Opaque"}};
    const auto result = validate(configuration);
    ASSERT_FALSE(result.has_value());
    EXPECT_EQ(result.error().code, ngen::ErrorCode::InvalidArgument);
    EXPECT_TRUE(mentions(result.error(), "Opaque")) << result.error().message;
}

TEST(RendererConfigurationTest, ValidateNamesTheStageWhenItsNameIsEmpty)
{
    RendererConfiguration configuration;
    configuration.stages = {{"Opaque"}, {""}};
    const auto result = validate(configuration);
    ASSERT_FALSE(result.has_value());
    EXPECT_EQ(result.error().code, ngen::ErrorCode::InvalidArgument);
    EXPECT_TRUE(mentions(result.error(), "stage 1")) << result.error().message;
}

TEST_F(RendererTest, CreateReturnsInvalidArgumentWhenConfigurationIsInvalid)
{
    RendererConfiguration none;
    none.stages.clear();
    const auto noStages = Renderer::create(device, none);
    ASSERT_FALSE(noStages.has_value());
    EXPECT_EQ(noStages.error().code, ngen::ErrorCode::InvalidArgument);

    RendererConfiguration twice;
    twice.stages = {{"Opaque"}, {"Opaque"}};
    const auto duplicate = Renderer::create(device, twice);
    ASSERT_FALSE(duplicate.has_value());
    EXPECT_EQ(duplicate.error().code, ngen::ErrorCode::InvalidArgument);
}

TEST_F(RendererTest, ConfigurationReturnsWhatCreateWasGiven)
{
    RendererConfiguration custom;
    custom.stages = {{"A"}, {"B"}};
    custom.clearColor = {1, 0.5f, 0.25f, 1};
    auto created = Renderer::create(device, custom);
    ASSERT_TRUE(created.has_value());
    EXPECT_EQ((*created)->configuration().clearColor, custom.clearColor);
    EXPECT_EQ((*created)->configuration().stages.size(), 2u);
}

TEST_F(RendererTest, StageFindsConfiguredNamesAndNotMissingOnes)
{
    EXPECT_EQ(renderer->stage("Opaque"), std::optional<StageId>(StageId{1}));
    EXPECT_FALSE(renderer->stage("Missing").has_value());
}

TEST(RendererConfigurationTest, StagesHaveNoDepthByDefaultAndNoDefaultStageHasDepth)
{
    EXPECT_FALSE(StageDescription{"Custom"}.depth);
    for (const StageDescription &stage : defaultStages())
    {
        EXPECT_FALSE(stage.depth) << stage.name;
    }
}
