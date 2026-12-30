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
    EXPECT_TRUE(mentions(result.error(), "the main stage list has no stages")) << result.error().message;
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

TEST(RendererConfigurationTest, ValidateNamesTheTextureStageListAtFault)
{
    const TextureTarget target{TextureFormat::R16G16B16A16Float, 1};
    struct Case
    {
        std::vector<TextureStageList> lists;
        const char *mention;
    };
    const std::vector<Case> cases{
        {{{"View", target}, {"View", target}}, "\"View\" is named more than once"},
        {{{"View", target}, {"", target}}, "textureLists[1] has an empty name"},
        {{{"View", target, {}}}, "\"View\" has no stages"},
        {{{"View", target, {{"UI"}, {"UI"}}}}, "\"UI\" of stage list \"View\""},
        {{{"View", target, {{"UI"}, {""}}}}, "stage 1 of stage list \"View\""},
        {{{"View", {TextureFormat::Depth, 1}}}, "\"View\" has a target of the format Depth"},
        {{{"View", {TextureFormat::R16G16B16A16Float, 3}}}, "\"View\" has a target of sampleCount 3"},
    };
    for (const Case &current : cases)
    {
        SCOPED_TRACE(current.mention);
        RendererConfiguration configuration;
        configuration.textureLists = current.lists;
        const auto result = validate(configuration);
        ASSERT_FALSE(result.has_value());
        EXPECT_EQ(result.error().code, ngen::ErrorCode::InvalidArgument);
        EXPECT_TRUE(mentions(result.error(), current.mention)) << result.error().message;
    }
}

TEST(RendererConfigurationTest, ValidateAcceptsTextureStageListsThatShareStageNamesAndEverySampleCount)
{
    RendererConfiguration configuration;
    for (const uint32_t samples : {1u, 2u, 4u, 8u})
    {
        configuration.textureLists.push_back({std::to_string(samples), {TextureFormat::R8G8B8A8Srgb, samples}});
    }
    EXPECT_TRUE(validate(configuration).has_value());
    // A list of a target alone has the default stages and an opaque black clear.
    EXPECT_EQ(configuration.textureLists[0].stages.size(), defaultStages().size());
    EXPECT_EQ(configuration.textureLists[0].clearColor, (std::array<float, 4>{0, 0, 0, 1}));
}

TEST(RendererConfigurationTest, ValidateNamesTheBudgetsRenderListsWhenThereAreNone)
{
    RendererConfiguration configuration;
    configuration.budget.renderLists = 0;
    const auto result = validate(configuration);
    ASSERT_FALSE(result.has_value());
    EXPECT_EQ(result.error().code, ngen::ErrorCode::InvalidArgument);
    EXPECT_TRUE(mentions(result.error(), "budget.renderLists")) << result.error().message;

    configuration.budget.renderLists = 1;
    EXPECT_TRUE(validate(configuration).has_value());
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

TEST_F(RendererTest, StageListAndStageFindATextureStageListAndItsStages)
{
    const auto created = Renderer::create(device, withView());
    ASSERT_TRUE(created.has_value());
    const Renderer &target = **created;
    EXPECT_EQ(target.stageList("View"), std::optional(StageListId{1}));
    EXPECT_FALSE(target.stageList("Missing").has_value());
    EXPECT_EQ(target.stage("UI", StageListId{1}), std::optional(StageId{1, {1}}));
    EXPECT_EQ(target.stage("UI"), std::optional(StageId{4}));
    EXPECT_FALSE(target.stage("Shadow", StageListId{1}).has_value());
    EXPECT_FALSE(target.stage("UI", StageListId{2}).has_value());
}

TEST(RendererConfigurationTest, StagesHaveNoDepthByDefaultAndNoDefaultStageHasDepth)
{
    EXPECT_FALSE(StageDescription{"Custom"}.depth);
    for (const StageDescription &stage : defaultStages())
    {
        EXPECT_FALSE(stage.depth) << stage.name;
    }
}
