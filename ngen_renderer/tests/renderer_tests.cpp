// Spec: renderer. Behaviour changes go through it.
#include "forwarding_device.h"

#include <ngen/renderer/renderer.h>
#include <ngen/rhi/fake_device.h>

#include <gtest/gtest.h>

#include <array>
#include <cstddef>
#include <cstring>
#include <span>
#include <optional>
#include <string_view>
#include <string>
#include <utility>
#include <vector>

using namespace ngen::renderer;
using namespace ngen::rhi;
using ngen::platform::NativeWindow;
using ngen::platform::PixelSize;
using ngen::platform::Win32Handles;
using ngen::renderer::tests::ForwardingDevice;

namespace
{
    const std::array<std::byte, 4> kBytecode{};

    // A matrix whose 16 elements are first, first + 1, ..., in Matrix4 order.
    Matrix4 counting(const float first)
    {
        Matrix4 matrix{};
        for (size_t i = 0; i < matrix.size(); ++i)
        {
            matrix[i] = first + static_cast<float>(i);
        }
        return matrix;
    }

    class RendererTest : public ::testing::Test
    {
    protected:
        RendererTest()
            : device([this] {
                  DeviceDescription description;
                  description.messageSink = [this](const Severity severity, const std::string_view text) {
                      if (severity != Severity::Info)
                      {
                          problems.emplace_back(text);
                      }
                  };
                  return FakeDevice(std::move(description));
              }())
        {
            EXPECT_TRUE(device.attachWindow(NativeWindow{Win32Handles{}}, PixelSize{640, 480}).has_value());
            auto created = Renderer::create(device, RendererConfiguration{});
            EXPECT_TRUE(created.has_value());
            renderer = std::move(*created);
        }

        // Nothing the renderer does should make the device report a warning or error, unless the test provoked
        // one itself by misusing the device.
        void TearDown() override
        {
            EXPECT_EQ(problems.size(), expectedProblems) << (problems.empty() ? "" : problems.front());
        }

        // A pipeline a draw item can use: one vertex binding and the Frame group, with that depth state.
        GraphicsPipelineDescription drawItemPipeline(const DepthState depth = {})
        {
            GraphicsPipelineDescription description;
            description.vertex = {device.createShader(ShaderDescription{kBytecode}).value(), "main"};
            description.fragment = {device.createShader(ShaderDescription{kBytecode}).value(), "main"};
            description.bindings = {{0, 12}};
            description.attributes = {{0, 0, Format::R32G32B32Float, 0}};
            description.groups[static_cast<size_t>(BindingSlot::Frame)] = Renderer::frameGroupLayout();
            description.depth = depth;
            return description;
        }

        PipelineHandle makePipeline(const DepthState depth = {})
        {
            return device.createPipeline(drawItemPipeline(depth)).value();
        }

        // The default stages with Opaque given depth.
        static RendererConfiguration opaqueDepth()
        {
            RendererConfiguration configuration;
            configuration.stages[1].depth = true;
            return configuration;
        }

        // A material a mesh item can use, made through the renderer's store: a test material with `parameterBytes`
        // parameter bytes (so a group when above 0) and no textures, made with `depth` when asked.
        static MaterialHandle makeMaterial(Renderer &target, const bool depth = true, const size_t parameterBytes = 16)
        {
            MaterialDescription description;
            description.spirv = kBytecode;
            description.parameters.assign(parameterBytes, std::byte{0x2a});
            description.depth = depth;
            return target.materials().create(description).value();
        }

        BufferHandle makeIndexBuffer()
        {
            return device.createBuffer(BufferDescription{128, BufferUsage::Index}).value();
        }

        // An item of `indexCount` Uint16 indices from offset 0, with the world matrix counting from 33.
        MeshItem mesh(const char *const stageName, const MaterialHandle material, const BufferHandle vertices,
                      const BufferHandle indices, const uint32_t indexCount = 36)
        {
            MeshItem result;
            result.stage = renderer->stage(stageName).value();
            result.material = material;
            result.vertexBuffers = {{0, vertices}};
            result.indexBuffer = {indices, IndexType::Uint16, 0};
            result.indexCount = indexCount;
            result.world = counting(33);
            return result;
        }

        static Camera camera()
        {
            return {counting(1), counting(17)};
        }

        BufferHandle makeBuffer()
        {
            return device.createBuffer(BufferDescription{256, BufferUsage::Vertex}).value();
        }

        DrawItem item(const char *const stageName, const PipelineHandle pipeline, const BufferHandle buffer,
                      const uint32_t vertexCount)
        {
            DrawItem draw;
            draw.stage = renderer->stage(stageName).value();
            draw.pipeline = pipeline;
            draw.vertexBuffers = {{0, buffer}};
            draw.vertexCount = vertexCount;
            return draw;
        }

        Sprite sprite(const char *const stageName, const TextureHandle texture, const SamplerHandle sampler,
                      const int32_t layer = 0)
        {
            Sprite result;
            result.stage = renderer->stage(stageName).value();
            result.layer = layer;
            result.texture = texture;
            result.sampler = sampler;
            result.position = {10, 20};
            result.size = {30, 40};
            return result;
        }

        TextureHandle makeTexture()
        {
            return device.createTexture(TextureDescription{4, 4}).value();
        }

        SamplerHandle makeSampler()
        {
            return device.createSampler(SamplerDescription{}).value();
        }

        const std::vector<RecordedCommand> &onlyFrame() const
        {
            EXPECT_EQ(device.frames().size(), 1u);
            return device.frames().front();
        }

        std::vector<std::string> problems;
        size_t expectedProblems = 0;
        FakeDevice device;
        std::unique_ptr<Renderer> renderer;
    };

    constexpr Barrier kInitial{SwapChainImage{}, ResourceState::Undefined, ResourceState::ColorAttachment};
    constexpr Barrier kBetween{SwapChainImage{}, ResourceState::ColorAttachment, ResourceState::ColorAttachment};
    const ColorTarget kClear{LoadOp::Clear, StoreOp::Store, {0, 0, 0, 1}};
    const ColorTarget kLoad{LoadOp::Load, StoreOp::Store, {0, 0, 0, 1}};

    // The group the renderer bound at BindingSlot::Frame first in the frame; null when it bound none.
    BindGroupHandle frameGroupIn(const std::vector<RecordedCommand> &frame)
    {
        for (const RecordedCommand &command : frame)
        {
            if (const auto *bind = std::get_if<BindGroupCommand>(&command); bind != nullptr &&
                                                                          bind->slot == BindingSlot::Frame)
            {
                return bind->group;
            }
        }
        return {};
    }

    bool mentions(const ngen::Error &error, const std::string &text)
    {
        return error.message.find(text) != std::string::npos;
    }
} // namespace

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

TEST_F(RendererTest, RenderRecordsStagesInConfigurationOrderWhenListOrderDiffers)
{
    const PipelineHandle p = makePipeline();
    const PipelineHandle q = makePipeline();
    const BufferHandle b = makeBuffer();
    const BufferHandle c = makeBuffer();

    RenderList list;
    list.add(item("UI", p, b, 3));
    list.add(item("Opaque", q, c, 6));

    const auto result = renderer->render(list);
    ASSERT_TRUE(result.has_value());
    EXPECT_EQ(*result, FrameResult::Presented);

    const BindGroupHandle f = frameGroupIn(onlyFrame());
    EXPECT_FALSE(f.isNull());
    const std::vector<RecordedCommand> expected{
        kInitial,
        BeginRenderingCommand{kClear},
        BindPipelineCommand{q},
        BindGroupCommand{BindingSlot::Frame, f},
        BindVertexBufferCommand{0, c, 0},
        DrawCommand{6, 1, 0, 0},
        EndRenderingCommand{},
        kBetween,
        BeginRenderingCommand{kLoad},
        BindPipelineCommand{p},
        BindGroupCommand{BindingSlot::Frame, f},
        BindVertexBufferCommand{0, b, 0},
        DrawCommand{3, 1, 0, 0},
        EndRenderingCommand{},
    };
    EXPECT_EQ(onlyFrame(), expected);
}

TEST_F(RendererTest, RenderBindsPipelineOnceWhenConsecutiveItemsShareIt)
{
    const PipelineHandle p = makePipeline();
    const BufferHandle b = makeBuffer();
    const BufferHandle c = makeBuffer();

    RenderList list;
    list.add(item("Opaque", p, b, 3));
    list.add(item("Opaque", p, c, 6));
    ASSERT_TRUE(renderer->render(list).has_value());

    const BindGroupHandle f = frameGroupIn(onlyFrame());
    EXPECT_FALSE(f.isNull());
    const std::vector<RecordedCommand> expected{
        kInitial,
        BeginRenderingCommand{kClear},
        BindPipelineCommand{p},
        BindGroupCommand{BindingSlot::Frame, f},
        BindVertexBufferCommand{0, b, 0},
        DrawCommand{3, 1, 0, 0},
        BindVertexBufferCommand{0, c, 0},
        DrawCommand{6, 1, 0, 0},
        EndRenderingCommand{},
    };
    EXPECT_EQ(onlyFrame(), expected);
}

TEST_F(RendererTest, RenderBindsAgainWhenThePipelineChangesWithinAStage)
{
    const PipelineHandle p = makePipeline();
    const PipelineHandle q = makePipeline();
    const BufferHandle b = makeBuffer();

    RenderList list;
    list.add(item("Opaque", p, b, 3));
    list.add(item("Opaque", q, b, 3));
    list.add(item("Opaque", p, b, 3));
    ASSERT_TRUE(renderer->render(list).has_value());

    size_t binds = 0;
    for (const RecordedCommand &command : onlyFrame())
    {
        binds += std::holds_alternative<BindPipelineCommand>(command) ? 1 : 0;
    }
    EXPECT_EQ(binds, 3u);
}

TEST_F(RendererTest, RenderBindsAgainWhenTheSamePipelineStartsANewStage)
{
    const PipelineHandle p = makePipeline();
    const BufferHandle b = makeBuffer();

    RenderList list;
    list.add(item("Opaque", p, b, 3));
    list.add(item("UI", p, b, 3));
    ASSERT_TRUE(renderer->render(list).has_value());

    size_t binds = 0;
    for (const RecordedCommand &command : onlyFrame())
    {
        binds += std::holds_alternative<BindPipelineCommand>(command) ? 1 : 0;
    }
    EXPECT_EQ(binds, 2u);
}

TEST_F(RendererTest, RenderPassesDrawArgumentsAndBufferOffsetsThrough)
{
    const PipelineHandle p = makePipeline();
    const BufferHandle b = makeBuffer();
    const BufferHandle c = makeBuffer();

    DrawItem draw = item("Opaque", p, b, 9);
    draw.vertexBuffers = {{0, b, 16}, {1, c, 8}};
    draw.instanceCount = 4;
    draw.firstVertex = 2;
    draw.firstInstance = 3;
    RenderList list;
    list.add(draw);
    ASSERT_TRUE(renderer->render(list).has_value());

    const BindGroupHandle f = frameGroupIn(onlyFrame());
    EXPECT_FALSE(f.isNull());
    const std::vector<RecordedCommand> expected{
        kInitial,
        BeginRenderingCommand{kClear},
        BindPipelineCommand{p},
        BindGroupCommand{BindingSlot::Frame, f},
        BindVertexBufferCommand{0, b, 16},
        BindVertexBufferCommand{1, c, 8},
        DrawCommand{9, 4, 2, 3},
        EndRenderingCommand{},
    };
    EXPECT_EQ(onlyFrame(), expected);
}

TEST_F(RendererTest, RenderClearsToConfiguredColorOnTheFirstPassOnly)
{
    RendererConfiguration custom;
    custom.clearColor = {0.1f, 0.2f, 0.3f, 1};
    auto created = Renderer::create(device, custom);
    ASSERT_TRUE(created.has_value());
    renderer = std::move(*created);

    const PipelineHandle p = makePipeline();
    const BufferHandle b = makeBuffer();
    RenderList list;
    list.add(item("Opaque", p, b, 3));
    list.add(item("UI", p, b, 3));
    ASSERT_TRUE(renderer->render(list).has_value());

    std::vector<ColorTarget> targets;
    for (const RecordedCommand &command : onlyFrame())
    {
        if (const auto *begin = std::get_if<BeginRenderingCommand>(&command))
        {
            targets.push_back(begin->target);
        }
    }
    ASSERT_EQ(targets.size(), 2u);
    EXPECT_EQ(targets[0].load, LoadOp::Clear);
    EXPECT_EQ(targets[0].clearColor, custom.clearColor);
    EXPECT_EQ(targets[1].load, LoadOp::Load);
}

TEST_F(RendererTest, RenderClearsWhenTheListIsEmpty)
{
    const auto result = renderer->render(RenderList{});
    ASSERT_TRUE(result.has_value());
    EXPECT_EQ(*result, FrameResult::Presented);

    const std::vector<RecordedCommand> expected{kInitial, BeginRenderingCommand{kClear}, EndRenderingCommand{}};
    EXPECT_EQ(onlyFrame(), expected);
}

TEST_F(RendererTest, RenderClearsToConfiguredColorWhenTheListIsEmpty)
{
    RendererConfiguration custom;
    custom.clearColor = {0.1f, 0.2f, 0.3f, 1};
    auto created = Renderer::create(device, custom);
    ASSERT_TRUE(created.has_value());
    ASSERT_TRUE((*created)->render(RenderList{}).has_value());
    ASSERT_EQ(device.frames().size(), 1u);
    const auto *const begin = std::get_if<BeginRenderingCommand>(&device.frames().front()[1]);
    ASSERT_NE(begin, nullptr);
    EXPECT_EQ(begin->target.clearColor, custom.clearColor);
}

TEST_F(RendererTest, RenderSkipsWhenTheDeviceIsSuspended)
{
    device.onSuspended();
    const auto result = renderer->render(RenderList{});
    ASSERT_TRUE(result.has_value());
    EXPECT_EQ(*result, FrameResult::Skipped);
    EXPECT_TRUE(device.frames().empty());
}

TEST_F(RendererTest, RenderNamesTheItemAndBeginsNoFrameWhenItsStageIsUnknown)
{
    const PipelineHandle p = makePipeline();
    const BufferHandle b = makeBuffer();

    RenderList list;
    DrawItem bad = item("Opaque", p, b, 3);
    bad.stage = StageId{9};
    list.add(bad);

    const auto result = renderer->render(list);
    ASSERT_FALSE(result.has_value());
    EXPECT_EQ(result.error().code, ngen::ErrorCode::InvalidArgument);
    EXPECT_TRUE(mentions(result.error(), "item 0")) << result.error().message;
    EXPECT_TRUE(device.frames().empty());

    // No frame was left begun: a valid list renders afterwards.
    EXPECT_EQ(renderer->render(RenderList{}).value_or(FrameResult::Skipped), FrameResult::Presented);
}

TEST_F(RendererTest, RenderNamesTheItemAndBeginsNoFrameWhenItsVertexCountIsZero)
{
    const PipelineHandle p = makePipeline();
    const BufferHandle b = makeBuffer();

    RenderList list;
    list.add(item("Opaque", p, b, 3));
    list.add(item("UI", p, b, 0));

    const auto result = renderer->render(list);
    ASSERT_FALSE(result.has_value());
    EXPECT_EQ(result.error().code, ngen::ErrorCode::InvalidArgument);
    EXPECT_TRUE(mentions(result.error(), "item 1")) << result.error().message;
    EXPECT_TRUE(device.frames().empty());
    EXPECT_EQ(renderer->render(RenderList{}).value_or(FrameResult::Skipped), FrameResult::Presented);
}

TEST_F(RendererTest, RenderRecordsTheSameFrameTwiceWhenGivenTheSameListTwice)
{
    const PipelineHandle p = makePipeline();
    const BufferHandle b = makeBuffer();
    RenderList list;
    list.add(item("Opaque", p, b, 3));

    ASSERT_TRUE(renderer->render(list).has_value());
    ASSERT_TRUE(renderer->render(list).has_value());
    ASSERT_EQ(device.frames().size(), 2u);
    // Each frame makes its own frame group, so the two differ only in that handle.
    std::vector<RecordedCommand> first = device.frames()[0];
    std::vector<RecordedCommand> second = device.frames()[1];
    EXPECT_NE(frameGroupIn(first), frameGroupIn(second));
    for (std::vector<RecordedCommand> *frame : {&first, &second})
    {
        for (RecordedCommand &command : *frame)
        {
            if (auto *bind = std::get_if<BindGroupCommand>(&command))
            {
                bind->group = {};
            }
        }
    }
    EXPECT_EQ(first, second);
}

TEST_F(RendererTest, RenderReturnsBeginFrameErrorUnchangedWhenAFrameIsAlreadyOpen)
{
    ASSERT_TRUE(device.beginFrame().has_value());
    expectedProblems = 1; // the device reports the second beginFrame

    const auto result = renderer->render(RenderList{});
    ASSERT_FALSE(result.has_value());
    EXPECT_EQ(result.error().code, ngen::ErrorCode::InvalidArgument);
    EXPECT_EQ(result.error().message, "beginFrame: a frame is already being recorded");

    ASSERT_TRUE(device.endFrame().has_value());
}

TEST_F(RendererTest, RenderReturnsEndFrameErrorUnchangedWhenEndFrameFails)
{
    ForwardingDevice failing(device);
    failing.failEndFrame = true;
    auto created = Renderer::create(failing, RendererConfiguration{});
    ASSERT_TRUE(created.has_value());

    const auto result = (*created)->render(RenderList{});
    ASSERT_FALSE(result.has_value());
    EXPECT_EQ(result.error().code, ngen::ErrorCode::DeviceLost);
    EXPECT_EQ(result.error().message, "endFrame failed for the test");
}

namespace
{
    // The groups bound at BindingSlot::Material, in order.
    std::vector<BindGroupHandle> materialGroups(const std::vector<RecordedCommand> &frame)
    {
        std::vector<BindGroupHandle> groups;
        for (const RecordedCommand &command : frame)
        {
            if (const auto *bind = std::get_if<BindGroupCommand>(&command); bind != nullptr &&
                                                                          bind->slot == BindingSlot::Material)
            {
                groups.push_back(bind->group);
            }
        }
        return groups;
    }

    std::vector<std::byte> floatBytes(const std::array<float, 2> &values)
    {
        const auto bytes = std::as_bytes(std::span(values));
        return {bytes.begin(), bytes.end()};
    }
} // namespace

TEST_F(RendererTest, RenderSortsSpritesByLayerAndBatchesNeighboursSharingATextureAndSampler)
{
    const TextureHandle t = makeTexture();
    const TextureHandle u = makeTexture();
    const SamplerHandle s = makeSampler();

    RenderList list;
    list.add(sprite("UI", t, s, 1)); // A
    list.add(sprite("UI", t, s, 0)); // B
    list.add(sprite("UI", u, s, 0)); // C
    list.add(sprite("UI", u, s, 0)); // D
    const auto result = renderer->render(list);
    ASSERT_TRUE(result.has_value());
    EXPECT_EQ(*result, FrameResult::Presented);

    const std::vector<RecordedCommand> &frame = onlyFrame();
    const BindGroupHandle f = frameGroupIn(frame);
    EXPECT_FALSE(f.isNull());
    const std::vector<BindGroupHandle> groups = materialGroups(frame);
    ASSERT_EQ(groups.size(), 3u);
    EXPECT_EQ(groups[0], groups[2]); // t+s is one group, reused
    EXPECT_NE(groups[0], groups[1]);

    // Frame: barrier, beginRendering, then the sprite pass.
    ASSERT_EQ(frame.size(), 13u);
    EXPECT_EQ(frame[12], RecordedCommand(EndRenderingCommand{}));
    const auto *const pipeline = std::get_if<BindPipelineCommand>(&frame[2]);
    const auto *const instances = std::get_if<BindVertexBufferCommand>(&frame[4]);
    ASSERT_NE(pipeline, nullptr);
    EXPECT_EQ(frame[3], RecordedCommand(BindGroupCommand{BindingSlot::Frame, f}));
    ASSERT_NE(instances, nullptr);
    EXPECT_EQ(instances->binding, 0u);
    EXPECT_EQ(instances->offset, 0u);
    EXPECT_EQ(frame[5], RecordedCommand(PushConstantsCommand{floatBytes({640, 480})}));
    EXPECT_EQ(frame[6], RecordedCommand(BindGroupCommand{BindingSlot::Material, groups[0]}));
    EXPECT_EQ(frame[7], RecordedCommand(DrawCommand{4, 1, 0, 0}));
    EXPECT_EQ(frame[8], RecordedCommand(BindGroupCommand{BindingSlot::Material, groups[1]}));
    EXPECT_EQ(frame[9], RecordedCommand(DrawCommand{4, 2, 0, 1}));
    EXPECT_EQ(frame[10], RecordedCommand(BindGroupCommand{BindingSlot::Material, groups[2]}));
    EXPECT_EQ(frame[11], RecordedCommand(DrawCommand{4, 1, 0, 3}));
}

TEST_F(RendererTest, RenderDoesNotBatchSpritesThatDifferInTheSamplerOrAreNotNeighbours)
{
    const TextureHandle t = makeTexture();
    const TextureHandle u = makeTexture();
    const SamplerHandle s = makeSampler();
    const SamplerHandle r = makeSampler();

    RenderList list;
    list.add(sprite("UI", t, s));
    list.add(sprite("UI", t, r));
    list.add(sprite("UI", u, r));
    list.add(sprite("UI", t, s));
    ASSERT_TRUE(renderer->render(list).has_value());

    size_t draws = 0;
    for (const RecordedCommand &command : onlyFrame())
    {
        if (const auto *draw = std::get_if<DrawCommand>(&command))
        {
            EXPECT_EQ(draw->instanceCount, 1u);
            EXPECT_EQ(draw->firstInstance, draws);
            ++draws;
        }
    }
    EXPECT_EQ(draws, 4u);
}

TEST_F(RendererTest, RenderDrawsNeighboursSharingATextureAndSamplerAsOneBatch)
{
    // Same texture and sampler, all neighbours: one batch, one bindGroup.
    const TextureHandle t = makeTexture();
    const SamplerHandle s = makeSampler();
    RenderList list;
    list.add(sprite("UI", t, s));
    list.add(sprite("UI", t, s));
    list.add(sprite("UI", t, s));
    ASSERT_TRUE(renderer->render(list).has_value());
    EXPECT_EQ(materialGroups(onlyFrame()).size(), 1u);
    EXPECT_EQ(onlyFrame().back(), RecordedCommand(EndRenderingCommand{}));
    EXPECT_EQ(onlyFrame()[onlyFrame().size() - 2], RecordedCommand(DrawCommand{4, 3, 0, 0}));
}

TEST_F(RendererTest, RenderDrawsTheItemsOfAStageBeforeItsSpritesInOnePass)
{
    const PipelineHandle p = makePipeline();
    const BufferHandle b = makeBuffer();
    const TextureHandle t = makeTexture();
    const SamplerHandle s = makeSampler();

    RenderList list;
    list.add(sprite("Opaque", t, s));
    list.add(item("Opaque", p, b, 3));
    ASSERT_TRUE(renderer->render(list).has_value());

    const std::vector<RecordedCommand> &frame = onlyFrame();
    const BindGroupHandle f = frameGroupIn(frame);
    EXPECT_FALSE(f.isNull());
    ASSERT_EQ(frame.size(), 13u);
    EXPECT_EQ(frame[0], RecordedCommand(kInitial));
    EXPECT_EQ(frame[1], RecordedCommand(BeginRenderingCommand{kClear}));
    EXPECT_EQ(frame[2], RecordedCommand(BindPipelineCommand{p}));
    EXPECT_EQ(frame[3], RecordedCommand(BindGroupCommand{BindingSlot::Frame, f}));
    EXPECT_EQ(frame[4], RecordedCommand(BindVertexBufferCommand{0, b, 0}));
    EXPECT_EQ(frame[5], RecordedCommand(DrawCommand{3, 1, 0, 0}));
    EXPECT_TRUE(std::holds_alternative<BindPipelineCommand>(frame[6]));
    EXPECT_NE(std::get<BindPipelineCommand>(frame[6]).pipeline, p);
    EXPECT_EQ(frame[7], RecordedCommand(BindGroupCommand{BindingSlot::Frame, f}));
    EXPECT_TRUE(std::holds_alternative<BindVertexBufferCommand>(frame[8]));
    EXPECT_TRUE(std::holds_alternative<PushConstantsCommand>(frame[9]));
    EXPECT_TRUE(std::holds_alternative<BindGroupCommand>(frame[10]));
    EXPECT_EQ(frame[11], RecordedCommand(DrawCommand{4, 1, 0, 0}));
    EXPECT_EQ(frame[12], RecordedCommand(EndRenderingCommand{}));
}

TEST_F(RendererTest, RenderAddsAPassForAStageWithSpritesAndNoItems)
{
    const TextureHandle t = makeTexture();
    const SamplerHandle s = makeSampler();
    RenderList list;
    list.add(sprite("Transparent", t, s));
    list.add(sprite("Opaque", t, s));
    ASSERT_TRUE(renderer->render(list).has_value());

    size_t begins = 0;
    for (const RecordedCommand &command : onlyFrame())
    {
        if (const auto *begin = std::get_if<BeginRenderingCommand>(&command))
        {
            EXPECT_EQ(begin->target.load, begins == 0 ? LoadOp::Clear : LoadOp::Load);
            ++begins;
        }
    }
    EXPECT_EQ(begins, 2u);
}

TEST_F(RendererTest, RenderNumbersSpriteInstancesInDrawOrderAcrossStages)
{
    const TextureHandle t = makeTexture();
    const SamplerHandle s = makeSampler();
    RenderList list;
    list.add(sprite("UI", t, s));
    list.add(sprite("Opaque", t, s));
    list.add(sprite("Opaque", t, s));
    ASSERT_TRUE(renderer->render(list).has_value());

    std::vector<DrawCommand> draws;
    for (const RecordedCommand &command : onlyFrame())
    {
        if (const auto *draw = std::get_if<DrawCommand>(&command))
        {
            draws.push_back(*draw);
        }
    }
    ASSERT_EQ(draws.size(), 2u);
    EXPECT_EQ(draws[0], (DrawCommand{4, 2, 0, 0})); // Opaque
    EXPECT_EQ(draws[1], (DrawCommand{4, 1, 0, 2})); // UI
}

TEST_F(RendererTest, RenderNamesTheSpriteAndBeginsNoFrameWhenItsWidthIsZero)
{
    const TextureHandle t = makeTexture();
    const SamplerHandle s = makeSampler();
    RenderList list;
    Sprite flat = sprite("UI", t, s);
    flat.size = {0, 40};
    list.add(flat);

    const auto result = renderer->render(list);
    ASSERT_FALSE(result.has_value());
    EXPECT_EQ(result.error().code, ngen::ErrorCode::InvalidArgument);
    EXPECT_TRUE(mentions(result.error(), "sprite 0")) << result.error().message;
    EXPECT_TRUE(device.frames().empty());
    EXPECT_EQ(renderer->render(RenderList{}).value_or(FrameResult::Skipped), FrameResult::Presented);
}

TEST_F(RendererTest, RenderNamesTheSpriteAndBeginsNoFrameWhenItsHeightIsZeroOrItsStageIsUnknown)
{
    const TextureHandle t = makeTexture();
    const SamplerHandle s = makeSampler();

    RenderList tall;
    tall.add(sprite("UI", t, s));
    Sprite flat = sprite("UI", t, s);
    flat.size = {10, 0};
    tall.add(flat);
    auto result = renderer->render(tall);
    ASSERT_FALSE(result.has_value());
    EXPECT_TRUE(mentions(result.error(), "sprite 1")) << result.error().message;

    RenderList stray;
    Sprite lost = sprite("UI", t, s);
    lost.stage = StageId{9};
    stray.add(lost);
    result = renderer->render(stray);
    ASSERT_FALSE(result.has_value());
    EXPECT_EQ(result.error().code, ngen::ErrorCode::InvalidArgument);
    EXPECT_TRUE(mentions(result.error(), "sprite 0")) << result.error().message;
    EXPECT_TRUE(device.frames().empty());
}

TEST_F(RendererTest, RenderFreesTheFramesBufferAndBindGroupsOnceTheFrameHasFinished)
{
    const TextureHandle t = makeTexture();
    const TextureHandle u = makeTexture();
    const SamplerHandle s = makeSampler();
    const size_t buffers = device.liveBuffers();
    const size_t groups = device.liveBindGroups();

    RenderList list;
    list.add(sprite("UI", t, s));
    list.add(sprite("UI", u, s));
    ASSERT_TRUE(renderer->render(list).has_value());

    device.completeFrames();
    ASSERT_TRUE(device.beginFrame().has_value());
    ASSERT_TRUE(device.endFrame().has_value());
    EXPECT_EQ(device.liveBuffers(), buffers);
    EXPECT_EQ(device.liveBindGroups(), groups);
}

TEST_F(RendererTest, RenderKeepsTheFramesBufferAndBindGroupsAliveWhileTheFrameIsInFlight)
{
    const TextureHandle t = makeTexture();
    const SamplerHandle s = makeSampler();
    const size_t buffers = device.liveBuffers();
    const size_t groups = device.liveBindGroups();

    RenderList list;
    list.add(sprite("UI", t, s));
    ASSERT_TRUE(renderer->render(list).has_value());
    // The instance buffer and the frame group's rotation and light pool buffers.
    EXPECT_EQ(device.liveBuffers(), buffers + 3);
    EXPECT_EQ(device.liveBindGroups(), groups + 2); // the (texture, sampler) group and the frame group
}

TEST_F(RendererTest, RenderCreatesNoSpriteResourcesWhenTheListHasNoSprites)
{
    const size_t buffers = device.liveBuffers();
    const size_t groups = device.liveBindGroups();
    ASSERT_TRUE(renderer->render(RenderList{}).has_value());
    EXPECT_EQ(device.liveBuffers(), buffers);
    EXPECT_EQ(device.liveBindGroups(), groups);
}

TEST_F(RendererTest, DestroyingTheRendererFreesItsShaderAndPipelineOnceFramesHaveFinished)
{
    const size_t shaders = device.liveShaders();
    const size_t pipelines = device.livePipelines();
    {
        auto created = Renderer::create(device, RendererConfiguration{});
        ASSERT_TRUE(created.has_value());
        EXPECT_GT(device.liveShaders(), shaders);
        EXPECT_GT(device.livePipelines(), pipelines);
    }
    device.completeFrames();
    ASSERT_TRUE(device.beginFrame().has_value());
    ASSERT_TRUE(device.endFrame().has_value());
    EXPECT_EQ(device.liveShaders(), shaders);
    EXPECT_EQ(device.livePipelines(), pipelines);
}

TEST_F(RendererTest, RenderEndsTheFrameAndReturnsTheErrorWhenABindGroupCannotBeCreated)
{
    const TextureHandle t = makeTexture();
    const SamplerHandle s = makeSampler();
    device.destroy(t); // a stale texture makes createBindGroup fail

    RenderList list;
    list.add(sprite("UI", t, s));
    const auto result = renderer->render(list);
    ASSERT_FALSE(result.has_value());
    EXPECT_EQ(result.error().code, ngen::ErrorCode::InvalidArgument);

    // The frame was closed, so the device can begin another.
    EXPECT_EQ(renderer->render(RenderList{}).value_or(FrameResult::Skipped), FrameResult::Presented);
}

TEST_F(RendererTest, ClearRemovesSpritesAsWellAsItems)
{
    RenderList list;
    list.add(sprite("UI", makeTexture(), makeSampler()));
    list.add(item("UI", makePipeline(), makeBuffer(), 3));
    ASSERT_EQ(list.sprites().size(), 1u);
    list.clear();
    EXPECT_TRUE(list.sprites().empty());
    EXPECT_TRUE(list.items().empty());
}

TEST_F(RendererTest, RenderEndsTheFrameWhenSpritesAreDrawnAndEndFrameFails)
{
    ForwardingDevice failing(device);
    failing.failEndFrame = true;
    auto created = Renderer::create(failing, RendererConfiguration{});
    ASSERT_TRUE(created.has_value());
    RenderList list;
    list.add(sprite("UI", makeTexture(), makeSampler()));
    const auto result = (*created)->render(list);
    ASSERT_FALSE(result.has_value());
    EXPECT_EQ(result.error().code, ngen::ErrorCode::DeviceLost);
}

namespace
{
    std::vector<float> floatsOf(const std::vector<std::byte> &bytes)
    {
        std::vector<float> values(bytes.size() / sizeof(float));
        std::memcpy(values.data(), bytes.data(), bytes.size());
        return values;
    }
} // namespace

TEST_F(RendererTest, CreateReturnsTheCreateShaderErrorUnchangedAndCreatesNothing)
{
    ForwardingDevice failing(device);
    failing.failCreateShader = true;
    const size_t pipelines = device.livePipelines();
    const size_t shaders = device.liveShaders();

    const auto created = Renderer::create(failing, RendererConfiguration{});
    ASSERT_FALSE(created.has_value());
    EXPECT_EQ(created.error().code, ngen::ErrorCode::DeviceLost);
    EXPECT_EQ(created.error().message, "createShader failed for the test");
    EXPECT_EQ(device.livePipelines(), pipelines);
    EXPECT_EQ(device.liveShaders(), shaders);
}

TEST_F(RendererTest, CreateReturnsTheCreatePipelineErrorUnchangedAndDestroysTheShader)
{
    ForwardingDevice failing(device);
    failing.failCreatePipeline = true;
    const size_t shaders = device.liveShaders();

    const auto created = Renderer::create(failing, RendererConfiguration{});
    ASSERT_FALSE(created.has_value());
    EXPECT_EQ(created.error().code, ngen::ErrorCode::DeviceLost);
    EXPECT_EQ(created.error().message, "createPipeline failed for the test");

    device.completeFrames();
    ASSERT_TRUE(device.beginFrame().has_value());
    ASSERT_TRUE(device.endFrame().has_value());
    EXPECT_EQ(device.liveShaders(), shaders);
}

TEST_F(RendererTest, CreateMakesTheSpritePipelineTheSpecDescribes)
{
    ForwardingDevice forwarding(device);
    const auto created = Renderer::create(forwarding, RendererConfiguration{});
    ASSERT_TRUE(created.has_value());
    ASSERT_TRUE(forwarding.lastPipeline.has_value());
    const GraphicsPipelineDescription &d = *forwarding.lastPipeline;

    EXPECT_EQ(d.vertex.entryPoint, "vertexMain");
    EXPECT_EQ(d.fragment.entryPoint, "fragmentMain");
    EXPECT_FALSE(d.vertex.shader.isNull());
    EXPECT_EQ(d.vertex.shader, d.fragment.shader);
    EXPECT_EQ(d.topology, Topology::TriangleStrip);
    EXPECT_EQ(d.cull, CullMode::None);
    EXPECT_EQ(d.blend, BlendMode::Alpha);
    ASSERT_EQ(d.bindings.size(), 1u);
    EXPECT_EQ(d.bindings[0].binding, 0u);
    EXPECT_EQ(d.bindings[0].stride, 48u);
    EXPECT_TRUE(d.bindings[0].perInstance);
    ASSERT_EQ(d.attributes.size(), 3u);
    for (uint32_t i = 0; i < 3; ++i)
    {
        EXPECT_EQ(d.attributes[i].location, i);
        EXPECT_EQ(d.attributes[i].binding, 0u);
        EXPECT_EQ(d.attributes[i].format, Format::R32G32B32A32Float);
        EXPECT_EQ(d.attributes[i].offset, i * 16u);
    }
    EXPECT_EQ(d.groups[static_cast<size_t>(BindingSlot::Frame)], Renderer::frameGroupLayout());
    EXPECT_TRUE(d.groups[static_cast<size_t>(BindingSlot::Pass)].bindings.empty());
    const BindGroupLayout material{{{0, BindingKind::SampledTexture}, {1, BindingKind::Sampler}}};
    EXPECT_EQ(d.groups[static_cast<size_t>(BindingSlot::Material)], material);
    EXPECT_EQ(d.pushConstantSize, 8u);
}

TEST_F(RendererTest, RenderWritesEachSpritesInstanceDataInDrawOrderAcrossStages)
{
    ForwardingDevice forwarding(device);
    auto created = Renderer::create(forwarding, RendererConfiguration{});
    ASSERT_TRUE(created.has_value());
    const TextureHandle t = makeTexture();
    const SamplerHandle s = makeSampler();

    Sprite ui = sprite("UI", t, s);
    ui.position = {1, 2};
    ui.size = {3, 4};
    ui.uv = {0.1f, 0.2f, 0.3f, 0.4f};
    ui.tint = {0.5f, 0.6f, 0.7f, 0.8f};
    Sprite high = sprite("Opaque", t, s, 5);
    high.position = {11, 12};
    Sprite low = sprite("Opaque", t, s, -5);
    low.position = {21, 22};

    RenderList list;
    list.add(ui);
    list.add(high);
    list.add(low);
    ASSERT_TRUE((*created)->render(list).has_value());

    // The frame group's rotation and light pool buffers are created and written first, then the instance buffer.
    ASSERT_EQ(forwarding.bufferDescriptions.size(), 3u);
    EXPECT_EQ(forwarding.bufferDescriptions[2].size, 3u * 48u);
    EXPECT_EQ(forwarding.bufferDescriptions[2].usage, BufferUsage::Vertex);
    ASSERT_EQ(forwarding.bufferWrites.size(), 3u);
    const std::vector<float> data = floatsOf(forwarding.bufferWrites[2]);
    ASSERT_EQ(data.size(), 36u);
    const std::vector<float> lowFloats{21, 22, 30, 40, 0, 0, 1, 1, 1, 1, 1, 1};
    const std::vector<float> highFloats{11, 12, 30, 40, 0, 0, 1, 1, 1, 1, 1, 1};
    const std::vector<float> uiFloats{1, 2, 3, 4, 0.1f, 0.2f, 0.3f, 0.4f, 0.5f, 0.6f, 0.7f, 0.8f};
    EXPECT_EQ(std::vector<float>(data.begin(), data.begin() + 12), lowFloats);
    EXPECT_EQ(std::vector<float>(data.begin() + 12, data.begin() + 24), highFloats);
    EXPECT_EQ(std::vector<float>(data.begin() + 24, data.end()), uiFloats);
}

TEST_F(RendererTest, RenderEndsTheFrameAndReturnsTheErrorWhenTheInstanceBufferCannotBeCreated)
{
    ForwardingDevice forwarding(device);
    auto created = Renderer::create(forwarding, RendererConfiguration{});
    ASSERT_TRUE(created.has_value());
    const TextureHandle t = makeTexture();
    const SamplerHandle s = makeSampler();
    const size_t groups = device.liveBindGroups();
    const size_t buffers = device.liveBuffers();

    forwarding.buffersAllowed = 2; // the frame group's rotation and light pool buffers are made first
    RenderList list;
    list.add(sprite("UI", t, s));
    const auto result = (*created)->render(list);
    ASSERT_FALSE(result.has_value());
    EXPECT_EQ(result.error().message, "createBuffer failed for the test");

    forwarding.buffersAllowed = SIZE_MAX;
    EXPECT_EQ((*created)->render(RenderList{}).value_or(FrameResult::Skipped), FrameResult::Presented);
    device.completeFrames();
    ASSERT_TRUE(device.beginFrame().has_value());
    ASSERT_TRUE(device.endFrame().has_value());
    EXPECT_EQ(device.liveBindGroups(), groups);
    EXPECT_EQ(device.liveBuffers(), buffers);
}

TEST_F(RendererTest, RenderPushesTheSwapChainWindowSizeAtThatFrame)
{
    device.onResized(PixelSize{800, 600});
    RenderList list;
    list.add(sprite("UI", makeTexture(), makeSampler()));
    ASSERT_TRUE(renderer->render(list).has_value());

    bool found = false;
    for (const RecordedCommand &command : onlyFrame())
    {
        if (const auto *push = std::get_if<PushConstantsCommand>(&command))
        {
            EXPECT_EQ(push->data, floatBytes({800, 600}));
            found = true;
        }
    }
    EXPECT_TRUE(found);
}

TEST_F(RendererTest, RenderCreatesOneBindGroupForAPairUsedInTwoStages)
{
    const TextureHandle t = makeTexture();
    const SamplerHandle s = makeSampler();
    const size_t groups = device.liveBindGroups();

    RenderList list;
    list.add(sprite("Opaque", t, s));
    list.add(sprite("UI", t, s));
    ASSERT_TRUE(renderer->render(list).has_value());

    EXPECT_EQ(device.liveBindGroups(), groups + 2); // the pair's group, and the frame group
    const std::vector<BindGroupHandle> bound = materialGroups(onlyFrame());
    ASSERT_EQ(bound.size(), 2u);
    EXPECT_EQ(bound[0], bound[1]);
}

namespace
{
    // The rotation the renderer wrote into the frame's uniform buffer: the 16-byte write.
    std::vector<float> writtenRotation(const ForwardingDevice &forwarding)
    {
        for (const std::vector<std::byte> &write : forwarding.bufferWrites)
        {
            if (write.size() == 16)
            {
                return floatsOf(write);
            }
        }
        return {};
    }

    // Where a clip position (x, y) lands under the rotation (a, b, c, d), as the shaders compute it.
    std::array<float, 2> rotated(const std::vector<float> &r, const float x, const float y)
    {
        return {r[0] * x + r[1] * y, r[2] * x + r[3] * y};
    }
} // namespace

TEST_F(RendererTest, FrameGroupLayoutIsTwoUniformBuffersAtBindingsZeroAndOne)
{
    const BindGroupLayout expected{{{0, BindingKind::UniformBuffer}, {1, BindingKind::UniformBuffer}}};
    EXPECT_EQ(Renderer::frameGroupLayout(), expected);
}

TEST_F(RendererTest, RenderBindsTheSameFrameGroupAfterEachPipelineAndPushesWindowSizeWhenTheSurfaceIsRotated)
{
    ForwardingDevice forwarding(device);
    auto created = Renderer::create(forwarding, RendererConfiguration{});
    ASSERT_TRUE(created.has_value());
    device.setSurfaceTransform(SurfaceTransform::Rotate90);

    const PipelineHandle p = makePipeline();
    const BufferHandle b = makeBuffer();
    RenderList list;
    list.add(item("Opaque", p, b, 3));
    list.add(sprite("Opaque", makeTexture(), makeSampler()));
    const auto result = (*created)->render(list);
    ASSERT_TRUE(result.has_value());
    EXPECT_EQ(*result, FrameResult::Presented);

    const std::vector<RecordedCommand> &frame = onlyFrame();
    const BindGroupHandle f = frameGroupIn(frame);
    EXPECT_FALSE(f.isNull());
    ASSERT_EQ(frame.size(), 13u);
    EXPECT_EQ(frame[2], RecordedCommand(BindPipelineCommand{p}));
    EXPECT_EQ(frame[3], RecordedCommand(BindGroupCommand{BindingSlot::Frame, f}));
    EXPECT_TRUE(std::holds_alternative<BindPipelineCommand>(frame[6]));
    EXPECT_NE(std::get<BindPipelineCommand>(frame[6]).pipeline, p); // the sprite pipeline
    EXPECT_EQ(frame[7], RecordedCommand(BindGroupCommand{BindingSlot::Frame, f}));
    EXPECT_EQ(frame[9], RecordedCommand(PushConstantsCommand{floatBytes({640, 480})}));

    ASSERT_GE(forwarding.bufferDescriptions.size(), 2u);
    EXPECT_EQ(forwarding.bufferDescriptions[0].usage, BufferUsage::Uniform);
    EXPECT_EQ(forwarding.bufferDescriptions[0].size, 16u);
    EXPECT_EQ(forwarding.bufferDescriptions[1].usage, BufferUsage::Uniform);
    EXPECT_EQ(forwarding.bufferDescriptions[1].size, kLightPoolBytes);
    EXPECT_EQ(writtenRotation(forwarding), (std::vector<float>{0, -1, 1, 0}));
}

TEST_F(RendererTest, RenderWritesTheIdentityRotationAndPushesTheSameSizeWhenTheSurfaceIsNotRotated)
{
    ForwardingDevice forwarding(device);
    auto created = Renderer::create(forwarding, RendererConfiguration{});
    ASSERT_TRUE(created.has_value());

    RenderList list;
    list.add(sprite("UI", makeTexture(), makeSampler()));
    ASSERT_TRUE((*created)->render(list).has_value());

    EXPECT_EQ(writtenRotation(forwarding), (std::vector<float>{1, 0, 0, 1}));
    bool found = false;
    for (const RecordedCommand &command : onlyFrame())
    {
        if (const auto *push = std::get_if<PushConstantsCommand>(&command))
        {
            EXPECT_EQ(push->data, floatBytes({640, 480}));
            found = true;
        }
    }
    EXPECT_TRUE(found);
}

TEST_F(RendererTest, RenderWritesTheRotationOfEachSurfaceTransform)
{
    ForwardingDevice forwarding(device);
    auto created = Renderer::create(forwarding, RendererConfiguration{});
    ASSERT_TRUE(created.has_value());

    struct Case
    {
        SurfaceTransform transform;
        std::vector<float> rotation;
    };
    const std::vector<Case> cases{
        {SurfaceTransform::Identity, {1, 0, 0, 1}},
        {SurfaceTransform::Rotate90, {0, -1, 1, 0}},
        {SurfaceTransform::Rotate180, {-1, 0, 0, -1}},
        {SurfaceTransform::Rotate270, {0, 1, -1, 0}},
    };
    RenderList list;
    list.add(item("Opaque", makePipeline(), makeBuffer(), 3));
    for (const Case &c : cases)
    {
        forwarding.bufferWrites.clear();
        device.setSurfaceTransform(c.transform);
        ASSERT_TRUE((*created)->render(list).has_value());
        EXPECT_EQ(writtenRotation(forwarding), c.rotation);
    }

    // Rotate90 takes clip (1, 0) to (0, 1).
    const std::array<float, 2> point = rotated(cases[1].rotation, 1, 0);
    EXPECT_EQ(point, (std::array<float, 2>{0, 1}));
}

TEST_F(RendererTest, RenderBindsTheFrameGroupForDrawItemsWhenThereAreNoSprites)
{
    const PipelineHandle p = makePipeline();
    RenderList list;
    list.add(item("Opaque", p, makeBuffer(), 3));
    ASSERT_TRUE(renderer->render(list).has_value());
    EXPECT_FALSE(frameGroupIn(onlyFrame()).isNull());
}

TEST_F(RendererTest, RenderCreatesNoUniformBufferOrBindGroupWhenThereAreNoItemsAndNoSprites)
{
    ForwardingDevice forwarding(device);
    auto created = Renderer::create(forwarding, RendererConfiguration{});
    ASSERT_TRUE(created.has_value());
    const size_t buffers = device.liveBuffers();
    const size_t groups = device.liveBindGroups();

    ASSERT_TRUE((*created)->render(RenderList{}).has_value());

    EXPECT_TRUE(forwarding.bufferDescriptions.empty());
    EXPECT_EQ(forwarding.bindGroupsCreated, 0u);
    EXPECT_EQ(device.liveBuffers(), buffers);
    EXPECT_EQ(device.liveBindGroups(), groups);
}

TEST_F(RendererTest, RenderFreesTheFrameGroupOnceTheFrameHasFinished)
{
    const size_t groups = device.liveBindGroups();
    RenderList list;
    list.add(item("Opaque", makePipeline(), makeBuffer(), 3));
    const size_t buffersWithItem = device.liveBuffers();
    ASSERT_TRUE(renderer->render(list).has_value());
    EXPECT_EQ(device.liveBuffers(), buffersWithItem + 2); // in flight: the rotation and the light pool
    EXPECT_EQ(device.liveBindGroups(), groups + 1);

    device.completeFrames();
    ASSERT_TRUE(device.beginFrame().has_value());
    ASSERT_TRUE(device.endFrame().has_value());
    EXPECT_EQ(device.liveBuffers(), buffersWithItem);
    EXPECT_EQ(device.liveBindGroups(), groups);
}

TEST_F(RendererTest, RenderEndsTheFrameAndReturnsTheErrorWhenTheFrameBufferCannotBeCreated)
{
    ForwardingDevice forwarding(device);
    auto created = Renderer::create(forwarding, RendererConfiguration{});
    ASSERT_TRUE(created.has_value());
    RenderList list;
    list.add(item("Opaque", makePipeline(), makeBuffer(), 3));

    forwarding.failCreateBuffer = true;
    const auto result = (*created)->render(list);
    ASSERT_FALSE(result.has_value());
    EXPECT_EQ(result.error().message, "createBuffer failed for the test");

    forwarding.failCreateBuffer = false;
    EXPECT_EQ((*created)->render(RenderList{}).value_or(FrameResult::Skipped), FrameResult::Presented);
}

TEST_F(RendererTest, RenderEndsTheFrameFreesTheBufferAndReturnsTheErrorWhenTheFrameGroupCannotBeCreated)
{
    ForwardingDevice forwarding(device);
    auto created = Renderer::create(forwarding, RendererConfiguration{});
    ASSERT_TRUE(created.has_value());
    RenderList list;
    list.add(item("Opaque", makePipeline(), makeBuffer(), 3));
    const size_t buffers = device.liveBuffers();
    const size_t groups = device.liveBindGroups();

    forwarding.bindGroupsAllowed = 0;
    const auto result = (*created)->render(list);
    ASSERT_FALSE(result.has_value());
    EXPECT_EQ(result.error().message, "createBindGroup failed for the test");

    // The frame was closed, and the uniform buffer made before the failure is freed once the frame finishes.
    forwarding.bindGroupsAllowed = SIZE_MAX;
    EXPECT_EQ((*created)->render(RenderList{}).value_or(FrameResult::Skipped), FrameResult::Presented);
    device.completeFrames();
    ASSERT_TRUE(device.beginFrame().has_value());
    ASSERT_TRUE(device.endFrame().has_value());
    EXPECT_EQ(device.liveBuffers(), buffers);
    EXPECT_EQ(device.liveBindGroups(), groups);
}

TEST_F(RendererTest, RenderEndsTheFrameFreesTheBufferAndReturnsTheErrorWhenTheFrameBufferCannotBeWritten)
{
    ForwardingDevice forwarding(device);
    auto created = Renderer::create(forwarding, RendererConfiguration{});
    ASSERT_TRUE(created.has_value());
    RenderList list;
    list.add(item("Opaque", makePipeline(), makeBuffer(), 3));
    const size_t buffers = device.liveBuffers();
    const size_t groups = device.liveBindGroups();

    forwarding.failWriteBuffer = true;
    const auto result = (*created)->render(list);
    ASSERT_FALSE(result.has_value());
    EXPECT_EQ(result.error().message, "writeBuffer failed for the test");

    // The frame was closed, and the uniform buffer made before the failure is freed once the frame finishes.
    forwarding.failWriteBuffer = false;
    EXPECT_EQ((*created)->render(RenderList{}).value_or(FrameResult::Skipped), FrameResult::Presented);
    device.completeFrames();
    ASSERT_TRUE(device.beginFrame().has_value());
    ASSERT_TRUE(device.endFrame().has_value());
    EXPECT_EQ(device.liveBuffers(), buffers);
    EXPECT_EQ(device.liveBindGroups(), groups);
}

namespace
{
    constexpr Barrier kDepthInitial{SwapChainDepth{}, ResourceState::Undefined, ResourceState::DepthAttachment};
    const DepthTarget kDepthClear{LoadOp::Clear, StoreOp::DontCare, 0};

    // The group the renderer bound at that slot first in the frame; null when it bound none.
    BindGroupHandle firstGroupAt(const std::vector<RecordedCommand> &frame, const BindingSlot slot)
    {
        for (const RecordedCommand &command : frame)
        {
            if (const auto *bind = std::get_if<BindGroupCommand>(&command); bind != nullptr && bind->slot == slot)
            {
                return bind->group;
            }
        }
        return {};
    }

    // The groups bound at that slot, in order.
    std::vector<BindGroupHandle> groupsAt(const std::vector<RecordedCommand> &frame, const BindingSlot slot)
    {
        std::vector<BindGroupHandle> groups;
        for (const RecordedCommand &command : frame)
        {
            if (const auto *bind = std::get_if<BindGroupCommand>(&command); bind != nullptr && bind->slot == slot)
            {
                groups.push_back(bind->group);
            }
        }
        return groups;
    }

    // A mesh item's push constants: its world matrix then the 12 words of its packed light set.
    std::vector<std::byte> meshPushBytes(const Matrix4 &world, const std::array<uint32_t, 12> &lightSet)
    {
        std::vector<std::byte> bytes(sizeof(Matrix4) + sizeof(lightSet));
        std::memcpy(bytes.data(), world.data(), sizeof(Matrix4));
        std::memcpy(bytes.data() + sizeof(Matrix4), lightSet.data(), sizeof(lightSet));
        return bytes;
    }

    // Every recorded command of that type, in order.
    template <typename Command>
    std::vector<Command> commandsOf(const std::vector<RecordedCommand> &frame)
    {
        std::vector<Command> found;
        for (const RecordedCommand &command : frame)
        {
            if (const auto *match = std::get_if<Command>(&command))
            {
                found.push_back(*match);
            }
        }
        return found;
    }

    std::vector<PipelineHandle> pipelinesBoundIn(const std::vector<RecordedCommand> &frame)
    {
        std::vector<PipelineHandle> pipelines;
        for (const BindPipelineCommand &bind : commandsOf<BindPipelineCommand>(frame))
        {
            pipelines.push_back(bind.pipeline);
        }
        return pipelines;
    }
} // namespace

TEST(RendererConfigurationTest, StagesHaveNoDepthByDefaultAndNoDefaultStageHasDepth)
{
    EXPECT_FALSE(StageDescription{"Custom"}.depth);
    for (const StageDescription &stage : defaultStages())
    {
        EXPECT_FALSE(stage.depth) << stage.name;
    }
}

TEST_F(RendererTest, PassGroupLayoutIsOneUniformBufferAtBindingZero)
{
    const BindGroupLayout expected{{{0, BindingKind::UniformBuffer}}};
    EXPECT_EQ(Renderer::passGroupLayout(), expected);
}

TEST_F(RendererTest, RenderDrawsAMeshItemThroughItsStagesCameraInAPassWithDepth)
{
    ForwardingDevice forwarding(device);
    auto created = Renderer::create(forwarding, opaqueDepth());
    ASSERT_TRUE(created.has_value());

    const MaterialHandle m = makeMaterial(**created);
    const MaterialBinding material = *(*created)->materials().find(m);
    forwarding.forgetResourceCalls();
    const BufferHandle v = makeBuffer();
    const BufferHandle i = makeIndexBuffer();
    RenderList list;
    list.setCamera((*created)->stage("Opaque").value(), camera());
    list.add(mesh("Opaque", m, v, i, 36));
    const auto result = (*created)->render(list);
    ASSERT_TRUE(result.has_value()) << result.error().message;
    EXPECT_EQ(*result, FrameResult::Presented);

    const std::vector<RecordedCommand> &frame = onlyFrame();
    const BindGroupHandle f = firstGroupAt(frame, BindingSlot::Frame);
    const BindGroupHandle c = firstGroupAt(frame, BindingSlot::Pass);
    EXPECT_FALSE(f.isNull());
    EXPECT_FALSE(c.isNull());
    EXPECT_NE(f, c);
    EXPECT_FALSE(material.group.isNull());
    const std::vector<RecordedCommand> expected{
        kInitial,
        kDepthInitial,
        BeginRenderingCommand{kClear, kDepthClear},
        BindPipelineCommand{material.pipeline},
        BindGroupCommand{BindingSlot::Frame, f},
        BindGroupCommand{BindingSlot::Pass, c},
        BindGroupCommand{BindingSlot::Material, material.group},
        BindVertexBufferCommand{0, v, 0},
        BindIndexBufferCommand{i, IndexType::Uint16, 0},
        PushConstantsCommand{meshPushBytes(counting(33), {})},
        DrawIndexedCommand{36, 1, 0, 0, 0},
        EndRenderingCommand{},
    };
    EXPECT_EQ(frame, expected);

    // The frame group's rotation and light pool buffers are made first, then the camera's: view, projection, then the
    // camera's world position, -Rᵀ·t of the view's 1 to 16 (rotation columns (1, 2, 3), (5, 6, 7), (9, 10, 11) and
    // translation (13, 14, 15)).
    ASSERT_EQ(forwarding.bufferDescriptions.size(), 3u);
    EXPECT_EQ(forwarding.bufferDescriptions[0].size, 16u);
    EXPECT_EQ(forwarding.bufferDescriptions[1].size, kLightPoolBytes);
    EXPECT_EQ(forwarding.bufferDescriptions[2].usage, BufferUsage::Uniform);
    EXPECT_EQ(forwarding.bufferDescriptions[2].size, 144u);
    ASSERT_EQ(forwarding.bufferWrites.size(), 3u);
    std::vector<float> oneTo32AndPosition(36);
    for (size_t index = 0; index < 32; ++index)
    {
        oneTo32AndPosition[index] = static_cast<float>(index + 1);
    }
    oneTo32AndPosition[32] = -86;
    oneTo32AndPosition[33] = -254;
    oneTo32AndPosition[34] = -422;
    oneTo32AndPosition[35] = 1;
    EXPECT_EQ(floatsOf(forwarding.bufferWrites[2]), oneTo32AndPosition);
}

TEST_F(RendererTest, RenderPassesMeshBufferOffsetsAndIndexRangesThrough)
{
    auto created = Renderer::create(device, opaqueDepth());
    ASSERT_TRUE(created.has_value());
    renderer = std::move(*created);

    const MaterialHandle m = makeMaterial(*renderer);
    const BufferHandle v = makeBuffer();
    const BufferHandle w = makeBuffer();
    const BufferHandle i = makeIndexBuffer();
    MeshItem item = mesh("Opaque", m, v, i, 12);
    item.vertexBuffers = {{0, v, 16}, {1, w, 8}};
    item.indexBuffer = {i, IndexType::Uint32, 8};
    item.firstIndex = 3;
    item.vertexOffset = -2;
    RenderList list;
    list.setCamera(renderer->stage("Opaque").value(), camera());
    list.add(item);
    ASSERT_TRUE(renderer->render(list).has_value());

    const std::vector<RecordedCommand> &frame = onlyFrame();
    ASSERT_EQ(frame.size(), 13u);
    EXPECT_EQ(frame[7], RecordedCommand(BindVertexBufferCommand{0, v, 16}));
    EXPECT_EQ(frame[8], RecordedCommand(BindVertexBufferCommand{1, w, 8}));
    EXPECT_EQ(frame[9], RecordedCommand(BindIndexBufferCommand{i, IndexType::Uint32, 8}));
    EXPECT_EQ(frame[11], RecordedCommand(DrawIndexedCommand{12, 1, 3, -2, 0}));
}

TEST_F(RendererTest, RenderCreatesAndBindsTheFrameAndCameraGroupsForAListHoldingOnlyAMeshItem)
{
    auto created = Renderer::create(device, opaqueDepth());
    ASSERT_TRUE(created.has_value());
    renderer = std::move(*created);
    const MaterialHandle m = makeMaterial(*renderer);
    const BufferHandle v = makeBuffer();
    const BufferHandle i = makeIndexBuffer();
    const size_t buffers = device.liveBuffers();
    const size_t groups = device.liveBindGroups();

    RenderList list;
    list.setCamera(renderer->stage("Opaque").value(), camera());
    list.add(mesh("Opaque", m, v, i));
    ASSERT_TRUE(renderer->render(list).has_value());

    EXPECT_EQ(device.liveBuffers(), buffers + 3);   // the frame's rotation and light pool, and the camera's
    EXPECT_EQ(device.liveBindGroups(), groups + 2); // the frame group and the camera group
    EXPECT_FALSE(firstGroupAt(onlyFrame(), BindingSlot::Frame).isNull());
    EXPECT_FALSE(firstGroupAt(onlyFrame(), BindingSlot::Pass).isNull());
    EXPECT_EQ(commandsOf<DrawIndexedCommand>(onlyFrame()).size(), 1u);
    // TearDown checks that no warning or error reached the sink.
}

TEST_F(RendererTest, RenderDrawsADepthTestingDrawItemInAStageWithDepth)
{
    auto created = Renderer::create(device, opaqueDepth());
    ASSERT_TRUE(created.has_value());
    renderer = std::move(*created);
    const PipelineHandle p = makePipeline(DepthState{true, true});
    const BufferHandle b = makeBuffer();

    RenderList list;
    list.add(item("Opaque", p, b, 3));
    ASSERT_TRUE(renderer->render(list).has_value());

    const std::vector<RecordedCommand> &frame = onlyFrame();
    const BindGroupHandle f = frameGroupIn(frame);
    const std::vector<RecordedCommand> expected{
        kInitial,
        kDepthInitial,
        BeginRenderingCommand{kClear, kDepthClear},
        BindPipelineCommand{p},
        BindGroupCommand{BindingSlot::Frame, f},
        BindVertexBufferCommand{0, b, 0},
        DrawCommand{3, 1, 0, 0},
        EndRenderingCommand{},
    };
    EXPECT_EQ(frame, expected);
    // TearDown checks that no warning or error reached the sink.
}

TEST_F(RendererTest, RenderBindsOnceForConsecutiveMeshItemsSharingAMaterial)
{
    auto created = Renderer::create(device, opaqueDepth());
    ASSERT_TRUE(created.has_value());
    renderer = std::move(*created);
    const MaterialHandle m = makeMaterial(*renderer);
    const BufferHandle v = makeBuffer();
    const BufferHandle i = makeIndexBuffer();

    RenderList list;
    list.setCamera(renderer->stage("Opaque").value(), camera());
    list.add(mesh("Opaque", m, v, i, 36));
    MeshItem second = mesh("Opaque", m, v, i, 6);
    second.world = counting(100);
    list.add(second);
    ASSERT_TRUE(renderer->render(list).has_value());

    const std::vector<RecordedCommand> &frame = onlyFrame();
    EXPECT_EQ(commandsOf<BindPipelineCommand>(frame).size(), 1u);
    EXPECT_EQ(groupsAt(frame, BindingSlot::Frame).size(), 1u);
    EXPECT_EQ(groupsAt(frame, BindingSlot::Pass).size(), 1u);
    EXPECT_EQ(groupsAt(frame, BindingSlot::Material).size(), 1u);
    const std::vector<PushConstantsCommand> pushes = commandsOf<PushConstantsCommand>(frame);
    ASSERT_EQ(pushes.size(), 2u);
    EXPECT_EQ(pushes[0].data, meshPushBytes(counting(33), {}));
    EXPECT_EQ(pushes[1].data, meshPushBytes(counting(100), {}));
    const std::vector<DrawIndexedCommand> draws = commandsOf<DrawIndexedCommand>(frame);
    ASSERT_EQ(draws.size(), 2u);
    EXPECT_EQ(draws[0], (DrawIndexedCommand{36, 1, 0, 0, 0}));
    EXPECT_EQ(draws[1], (DrawIndexedCommand{6, 1, 0, 0, 0}));
}

TEST_F(RendererTest, RenderBindsThePipelineAndAllThreeGroupsAgainWhenTheMeshMaterialChanges)
{
    auto created = Renderer::create(device, opaqueDepth());
    ASSERT_TRUE(created.has_value());
    renderer = std::move(*created);
    const MaterialHandle m = makeMaterial(*renderer);
    const MaterialHandle n = makeMaterial(*renderer);
    const MaterialBinding first = *renderer->materials().find(m);
    const MaterialBinding second = *renderer->materials().find(n);
    ASSERT_NE(second.group, first.group);
    const BufferHandle v = makeBuffer();
    const BufferHandle i = makeIndexBuffer();

    RenderList list;
    list.setCamera(renderer->stage("Opaque").value(), camera());
    list.add(mesh("Opaque", m, v, i));
    list.add(mesh("Opaque", n, v, i));
    ASSERT_TRUE(renderer->render(list).has_value());

    const std::vector<RecordedCommand> &frame = onlyFrame();
    const BindGroupHandle f = firstGroupAt(frame, BindingSlot::Frame);
    const BindGroupHandle c = firstGroupAt(frame, BindingSlot::Pass);
    ASSERT_EQ(frame.size(), 20u);
    EXPECT_EQ(frame[3], RecordedCommand(BindPipelineCommand{first.pipeline}));
    EXPECT_EQ(frame[4], RecordedCommand(BindGroupCommand{BindingSlot::Frame, f}));
    EXPECT_EQ(frame[5], RecordedCommand(BindGroupCommand{BindingSlot::Pass, c}));
    EXPECT_EQ(frame[6], RecordedCommand(BindGroupCommand{BindingSlot::Material, first.group}));
    EXPECT_EQ(frame[11], RecordedCommand(BindPipelineCommand{second.pipeline}));
    EXPECT_EQ(frame[12], RecordedCommand(BindGroupCommand{BindingSlot::Frame, f}));
    EXPECT_EQ(frame[13], RecordedCommand(BindGroupCommand{BindingSlot::Pass, c}));
    EXPECT_EQ(frame[14], RecordedCommand(BindGroupCommand{BindingSlot::Material, second.group}));
    EXPECT_EQ(commandsOf<BindPipelineCommand>(frame).size(), 2u);
}

TEST_F(RendererTest, RenderBindsAMeshItemsMaterialAgainAfterADrawItemBoundItsPipeline)
{
    auto created = Renderer::create(device, opaqueDepth());
    ASSERT_TRUE(created.has_value());
    renderer = std::move(*created);
    const MaterialHandle m = makeMaterial(*renderer);
    const MaterialBinding material = *renderer->materials().find(m);
    const BufferHandle v = makeBuffer();
    const BufferHandle i = makeIndexBuffer();

    RenderList list;
    list.setCamera(renderer->stage("Opaque").value(), camera());
    list.add(item("Opaque", material.pipeline, v, 3));
    list.add(mesh("Opaque", m, v, i));
    // The draw item's draw is refused, because the material's pipeline needs a camera group, a material group and
    // push constants that a draw item does not provide. That misuse is the test's own.
    expectedProblems = 1;
    ASSERT_TRUE(renderer->render(list).has_value());

    const std::vector<RecordedCommand> &frame = onlyFrame();
    const BindGroupHandle f = firstGroupAt(frame, BindingSlot::Frame);
    const BindGroupHandle c = firstGroupAt(frame, BindingSlot::Pass);
    const std::vector<RecordedCommand> expected{
        kInitial,
        kDepthInitial,
        BeginRenderingCommand{kClear, kDepthClear},
        BindPipelineCommand{material.pipeline},
        BindGroupCommand{BindingSlot::Frame, f},
        BindVertexBufferCommand{0, v, 0},
        BindPipelineCommand{material.pipeline},
        BindGroupCommand{BindingSlot::Frame, f},
        BindGroupCommand{BindingSlot::Pass, c},
        BindGroupCommand{BindingSlot::Material, material.group},
        BindVertexBufferCommand{0, v, 0},
        BindIndexBufferCommand{i, IndexType::Uint16, 0},
        PushConstantsCommand{meshPushBytes(counting(33), {})},
        DrawIndexedCommand{36, 1, 0, 0, 0},
        EndRenderingCommand{},
    };
    EXPECT_EQ(frame, expected);
}

TEST_F(RendererTest, RenderDrawsDrawItemsThenMeshItemsThenSpritesInAStagesPass)
{
    ForwardingDevice forwarding(device);
    auto created = Renderer::create(forwarding, opaqueDepth());
    ASSERT_TRUE(created.has_value());
    ASSERT_EQ(forwarding.createdPipelines.size(), 2u);
    const PipelineHandle p = makePipeline(DepthState{true, true});
    const MaterialHandle m = makeMaterial(**created);
    const PipelineHandle mp = (*created)->materials().find(m)->pipeline;
    const BufferHandle v = makeBuffer();
    const BufferHandle i = makeIndexBuffer();

    // Added in the reverse of the order they are drawn in.
    RenderList list;
    list.add(sprite("Opaque", makeTexture(), makeSampler()));
    list.add(mesh("Opaque", m, v, i));
    list.add(item("Opaque", p, v, 3));
    list.setCamera((*created)->stage("Opaque").value(), camera());
    ASSERT_TRUE((*created)->render(list).has_value());

    EXPECT_EQ(commandsOf<BeginRenderingCommand>(onlyFrame()).size(), 1u);
    EXPECT_EQ(pipelinesBoundIn(onlyFrame()), (std::vector<PipelineHandle>{p, mp, forwarding.createdPipelines[1]}));
}

TEST_F(RendererTest, RenderDrawsSpritesWithTheDepthSpritePipelineOnlyInPassesWithDepth)
{
    ForwardingDevice forwarding(device);
    auto created = Renderer::create(forwarding, opaqueDepth());
    ASSERT_TRUE(created.has_value());
    ASSERT_EQ(forwarding.createdPipelines.size(), 2u);
    const PipelineHandle spritePipeline = forwarding.createdPipelines[0];
    const PipelineHandle depthSpritePipeline = forwarding.createdPipelines[1];

    const MaterialHandle m = makeMaterial(**created);
    const PipelineHandle mp = (*created)->materials().find(m)->pipeline;
    const BufferHandle v = makeBuffer();
    const BufferHandle i = makeIndexBuffer();
    const TextureHandle t = makeTexture();
    const SamplerHandle s = makeSampler();

    RenderList list;
    list.setCamera((*created)->stage("Opaque").value(), camera());
    list.add(mesh("Opaque", m, v, i));
    list.add(sprite("UI", t, s));
    list.add(sprite("Opaque", t, s));
    ASSERT_TRUE((*created)->render(list).has_value());

    const std::vector<RecordedCommand> &frame = onlyFrame();
    size_t depthBarriers = 0;
    for (const Barrier &barrier : commandsOf<Barrier>(frame))
    {
        depthBarriers += std::holds_alternative<SwapChainDepth>(barrier.target) ? 1 : 0;
    }
    EXPECT_EQ(depthBarriers, 1u);

    const std::vector<BeginRenderingCommand> begins = commandsOf<BeginRenderingCommand>(frame);
    ASSERT_EQ(begins.size(), 2u);
    EXPECT_TRUE(begins[0].depth.has_value());  // Opaque
    EXPECT_FALSE(begins[1].depth.has_value()); // UI

    EXPECT_NE(spritePipeline, depthSpritePipeline);
    EXPECT_EQ(pipelinesBoundIn(frame), (std::vector<PipelineHandle>{mp, depthSpritePipeline, spritePipeline}));
    // TearDown checks that no warning or error reached the sink.
}

TEST_F(RendererTest, RenderImportsDepthOnceAndMakesOneCameraGroupPerStageWithMeshItems)
{
    ForwardingDevice forwarding(device);
    RendererConfiguration configuration = opaqueDepth();
    configuration.stages[2].depth = true; // Transparent
    auto created = Renderer::create(forwarding, configuration);
    ASSERT_TRUE(created.has_value());

    const MaterialHandle m = makeMaterial(**created);
    forwarding.forgetResourceCalls();
    const BufferHandle v = makeBuffer();
    const BufferHandle i = makeIndexBuffer();
    const StageId opaque = (*created)->stage("Opaque").value();
    const StageId transparent = (*created)->stage("Transparent").value();
    const StageId ui = (*created)->stage("UI").value();

    RenderList list;
    list.setCamera(transparent, {counting(201), counting(217)});
    list.setCamera(opaque, camera());
    list.setCamera(ui, {counting(301), counting(317)}); // a camera alone adds no pass and no group
    MeshItem behind = mesh("Opaque", m, v, i);
    behind.stage = transparent;
    list.add(behind);
    list.add(mesh("Opaque", m, v, i));
    ASSERT_TRUE((*created)->render(list).has_value());

    const std::vector<RecordedCommand> &frame = onlyFrame();
    const std::vector<BeginRenderingCommand> begins = commandsOf<BeginRenderingCommand>(frame);
    ASSERT_EQ(begins.size(), 2u);
    ASSERT_TRUE(begins[0].depth.has_value());
    ASSERT_TRUE(begins[1].depth.has_value());
    EXPECT_EQ(begins[0].depth->load, LoadOp::Clear);
    EXPECT_EQ(begins[1].depth->load, LoadOp::Load);
    const Barrier depthBetween{SwapChainDepth{}, ResourceState::DepthAttachment, ResourceState::DepthAttachment};
    const std::vector<Barrier> barriers = commandsOf<Barrier>(frame);
    EXPECT_EQ(barriers, (std::vector<Barrier>{kInitial, kDepthInitial, kBetween, depthBetween}));

    // Uniform buffers: the frame's two, then Opaque's camera, then Transparent's, each holding its stage's camera.
    ASSERT_EQ(forwarding.bufferDescriptions.size(), 4u);
    ASSERT_EQ(forwarding.bufferWrites.size(), 4u);
    EXPECT_EQ(floatsOf(forwarding.bufferWrites[2]).front(), 1.0f);
    EXPECT_EQ(floatsOf(forwarding.bufferWrites[3]).front(), 201.0f);
    const std::vector<BindGroupHandle> passGroups = groupsAt(frame, BindingSlot::Pass);
    ASSERT_EQ(passGroups.size(), 2u);
    EXPECT_NE(passGroups[0], passGroups[1]);
}

TEST_F(RendererTest, RenderNamesTheMeshItemAndBeginsNoFrameWhenItsStageHasNoCamera)
{
    const MaterialHandle m = makeMaterial(*renderer, false);
    RenderList list;
    list.setCamera(renderer->stage("UI").value(), camera());
    list.add(mesh("Opaque", m, makeBuffer(), makeIndexBuffer()));

    const auto result = renderer->render(list);
    ASSERT_FALSE(result.has_value());
    EXPECT_EQ(result.error().code, ngen::ErrorCode::InvalidArgument);
    EXPECT_TRUE(mentions(result.error(), "mesh item 0")) << result.error().message;
    EXPECT_TRUE(device.frames().empty());
    EXPECT_EQ(renderer->render(RenderList{}).value_or(FrameResult::Skipped), FrameResult::Presented);
}

TEST_F(RendererTest, RenderNamesTheMeshItemAndBeginsNoFrameWhenItsIndexCountIsZero)
{
    const MaterialHandle m = makeMaterial(*renderer, false);
    RenderList list;
    list.setCamera(renderer->stage("Opaque").value(), camera());
    list.add(mesh("Opaque", m, makeBuffer(), makeIndexBuffer(), 0));

    const auto result = renderer->render(list);
    ASSERT_FALSE(result.has_value());
    EXPECT_EQ(result.error().code, ngen::ErrorCode::InvalidArgument);
    EXPECT_TRUE(mentions(result.error(), "mesh item 0")) << result.error().message;
    EXPECT_TRUE(device.frames().empty());
    EXPECT_EQ(renderer->render(RenderList{}).value_or(FrameResult::Skipped), FrameResult::Presented);
}

TEST_F(RendererTest, RenderNamesTheMeshItemAndBeginsNoFrameWhenItsStageIsUnknown)
{
    const MaterialHandle m = makeMaterial(*renderer, false);
    RenderList list;
    list.setCamera(renderer->stage("Opaque").value(), camera());
    MeshItem stray = mesh("Opaque", m, makeBuffer(), makeIndexBuffer());
    stray.stage = StageId{9};
    list.add(stray);

    const auto result = renderer->render(list);
    ASSERT_FALSE(result.has_value());
    EXPECT_EQ(result.error().code, ngen::ErrorCode::InvalidArgument);
    EXPECT_TRUE(mentions(result.error(), "mesh item 0")) << result.error().message;
    EXPECT_TRUE(device.frames().empty());
    EXPECT_EQ(renderer->render(RenderList{}).value_or(FrameResult::Skipped), FrameResult::Presented);
}

TEST_F(RendererTest, RenderNamesTheStageAndBeginsNoFrameWhenACameraIsSetForAnUnknownStage)
{
    RenderList list;
    list.setCamera(StageId{9}, camera());

    const auto result = renderer->render(list);
    ASSERT_FALSE(result.has_value());
    EXPECT_EQ(result.error().code, ngen::ErrorCode::InvalidArgument);
    EXPECT_TRUE(mentions(result.error(), "stage 9")) << result.error().message;
    EXPECT_TRUE(device.frames().empty());
    EXPECT_EQ(renderer->render(RenderList{}).value_or(FrameResult::Skipped), FrameResult::Presented);
}

TEST_F(RendererTest, RenderRecordsOnlyTheClearPassAndCreatesNothingForAListHoldingOnlyACamera)
{
    ForwardingDevice forwarding(device);
    auto created = Renderer::create(forwarding, opaqueDepth());
    ASSERT_TRUE(created.has_value());
    const size_t buffers = device.liveBuffers();
    const size_t groups = device.liveBindGroups();

    RenderList list;
    list.setCamera((*created)->stage("Opaque").value(), camera());
    const auto result = (*created)->render(list);
    ASSERT_TRUE(result.has_value());
    EXPECT_EQ(*result, FrameResult::Presented);

    const std::vector<RecordedCommand> expected{kInitial, BeginRenderingCommand{kClear}, EndRenderingCommand{}};
    EXPECT_EQ(onlyFrame(), expected);
    EXPECT_TRUE(forwarding.bufferDescriptions.empty());
    EXPECT_EQ(forwarding.bindGroupsCreated, 0u);
    EXPECT_EQ(device.liveBuffers(), buffers);
    EXPECT_EQ(device.liveBindGroups(), groups);
}

TEST_F(RendererTest, SetCameraReplacesAStagesCameraAndClearRemovesMeshItemsAndCameras)
{
    const StageId opaque = renderer->stage("Opaque").value();
    const StageId ui = renderer->stage("UI").value();
    RenderList list;
    list.setCamera(ui, {counting(100), counting(116)});
    list.setCamera(opaque, {counting(200), counting(216)});
    list.setCamera(ui, camera());

    // One entry per stage, in the order each stage's camera was first set, holding the last one set.
    ASSERT_EQ(list.cameras().size(), 2u);
    EXPECT_EQ(list.cameras()[0].stage, ui);
    EXPECT_EQ(list.cameras()[0].camera.view, counting(1));
    EXPECT_EQ(list.cameras()[0].camera.projection, counting(17));
    EXPECT_EQ(list.cameras()[1].stage, opaque);
    EXPECT_EQ(list.cameras()[1].camera.view, counting(200));

    const MaterialHandle m = makeMaterial(*renderer, false);
    list.add(mesh("Opaque", m, makeBuffer(), makeIndexBuffer()));
    list.add(mesh("UI", m, makeBuffer(), makeIndexBuffer()));
    ASSERT_EQ(list.meshes().size(), 2u);
    EXPECT_EQ(list.meshes()[0].stage, opaque);
    EXPECT_EQ(list.meshes()[1].stage, ui);

    list.clear();
    EXPECT_TRUE(list.meshes().empty());
    EXPECT_TRUE(list.cameras().empty());
}

TEST_F(RendererTest, RenderFreesTheFrameAndCameraGroupsOnceAFrameWithMeshItemsHasFinished)
{
    auto created = Renderer::create(device, opaqueDepth());
    ASSERT_TRUE(created.has_value());
    renderer = std::move(*created);
    const MaterialHandle m = makeMaterial(*renderer);
    const BufferHandle v = makeBuffer();
    const BufferHandle i = makeIndexBuffer();
    const size_t buffers = device.liveBuffers();
    const size_t groups = device.liveBindGroups();

    RenderList list;
    list.setCamera(renderer->stage("Opaque").value(), camera());
    list.add(mesh("Opaque", m, v, i));
    ASSERT_TRUE(renderer->render(list).has_value());
    EXPECT_EQ(device.liveBuffers(), buffers + 3); // in flight

    device.completeFrames();
    ASSERT_TRUE(device.beginFrame().has_value());
    ASSERT_TRUE(device.endFrame().has_value());
    EXPECT_EQ(device.liveBuffers(), buffers);
    EXPECT_EQ(device.liveBindGroups(), groups);
}

TEST_F(RendererTest, RenderBindsNoMaterialGroupWhenTheMaterialHasNoParametersAndNoTextures)
{
    auto created = Renderer::create(device, opaqueDepth());
    ASSERT_TRUE(created.has_value());
    renderer = std::move(*created);
    const MaterialHandle m = makeMaterial(*renderer, true, 0);
    const MaterialBinding material = *renderer->materials().find(m);
    ASSERT_TRUE(material.group.isNull());

    RenderList list;
    list.setCamera(renderer->stage("Opaque").value(), camera());
    list.add(mesh("Opaque", m, makeBuffer(), makeIndexBuffer()));
    ASSERT_TRUE(renderer->render(list).has_value());

    const std::vector<RecordedCommand> &frame = onlyFrame();
    EXPECT_TRUE(groupsAt(frame, BindingSlot::Material).empty());
    EXPECT_EQ(pipelinesBoundIn(frame), std::vector<PipelineHandle>{material.pipeline});
    EXPECT_EQ(commandsOf<DrawIndexedCommand>(frame).size(), 1u);
    // TearDown checks that no warning or error reached the sink.
}

TEST_F(RendererTest, RenderNamesTheMeshItemAndBeginsNoFrameWhenItsMaterialWasDestroyed)
{
    const MaterialHandle m = makeMaterial(*renderer, false);
    renderer->materials().destroy(m);
    RenderList list;
    list.setCamera(renderer->stage("Opaque").value(), camera());
    list.add(mesh("Opaque", m, makeBuffer(), makeIndexBuffer()));

    const auto result = renderer->render(list);
    ASSERT_FALSE(result.has_value());
    EXPECT_EQ(result.error().code, ngen::ErrorCode::InvalidArgument);
    EXPECT_TRUE(mentions(result.error(), "mesh item 0")) << result.error().message;
    EXPECT_TRUE(device.frames().empty());
    EXPECT_EQ(renderer->render(RenderList{}).value_or(FrameResult::Skipped), FrameResult::Presented);
}

TEST_F(RendererTest, RenderNamesTheMeshItemAndBeginsNoFrameWhenItsMaterialIsNull)
{
    RenderList list;
    list.setCamera(renderer->stage("Opaque").value(), camera());
    list.add(mesh("Opaque", MaterialHandle{}, makeBuffer(), makeIndexBuffer()));
    list.add(mesh("Opaque", makeMaterial(*renderer, false), makeBuffer(), makeIndexBuffer()));

    const auto result = renderer->render(list);
    ASSERT_FALSE(result.has_value());
    EXPECT_EQ(result.error().code, ngen::ErrorCode::InvalidArgument);
    EXPECT_TRUE(mentions(result.error(), "mesh item 0")) << result.error().message;
    EXPECT_TRUE(device.frames().empty());
}

TEST_F(RendererTest, MaterialsAreMadeOnTheRenderersDeviceWithTheFrameAndPassLayouts)
{
    ForwardingDevice forwarding(device);
    auto created = Renderer::create(forwarding, RendererConfiguration{});
    ASSERT_TRUE(created.has_value());
    const MaterialHandle m = makeMaterial(**created, false);

    ASSERT_EQ(forwarding.pipelineDescriptions.size(), 2u); // the sprite pipeline, then the material's
    const GraphicsPipelineDescription &description = forwarding.pipelineDescriptions[1];
    EXPECT_EQ(description.groups[static_cast<size_t>(BindingSlot::Frame)], Renderer::frameGroupLayout());
    EXPECT_EQ(description.groups[static_cast<size_t>(BindingSlot::Pass)], Renderer::passGroupLayout());
    EXPECT_EQ(description.depth, DepthState{});
    EXPECT_EQ((*created)->materials().find(m)->pipeline, forwarding.createdPipelines[1]);
    const Renderer &constRenderer = **created;
    EXPECT_EQ(constRenderer.materials().size(), 1u);
}

TEST_F(RendererTest, DestroyingTheRendererFreesItsLiveMaterialsOnceFramesHaveFinished)
{
    const size_t shaders = device.liveShaders();
    const size_t pipelines = device.livePipelines();
    const size_t buffers = device.liveBuffers();
    const size_t groups = device.liveBindGroups();
    {
        auto created = Renderer::create(device, opaqueDepth());
        ASSERT_TRUE(created.has_value());
        makeMaterial(**created);
        makeMaterial(**created, false);
        EXPECT_EQ((*created)->materials().size(), 2u);
        EXPECT_GT(device.liveBuffers(), buffers);
        EXPECT_GT(device.liveBindGroups(), groups);
    }
    device.completeFrames();
    ASSERT_TRUE(device.beginFrame().has_value());
    ASSERT_TRUE(device.endFrame().has_value());
    EXPECT_EQ(device.liveShaders(), shaders);
    EXPECT_EQ(device.livePipelines(), pipelines);
    EXPECT_EQ(device.liveBuffers(), buffers);
    EXPECT_EQ(device.liveBindGroups(), groups);
}

TEST_F(RendererTest, CreateMakesOneSpritePipelineWithoutADepthStageAndTwoWithOne)
{
    const size_t pipelines = device.livePipelines();
    const size_t shaders = device.liveShaders();
    {
        auto plain = Renderer::create(device, RendererConfiguration{});
        ASSERT_TRUE(plain.has_value());
        EXPECT_EQ(device.livePipelines(), pipelines + 1);
    }
    {
        auto withDepth = Renderer::create(device, opaqueDepth());
        ASSERT_TRUE(withDepth.has_value());
        // The first renderer's pipeline is freed only by the next beginFrame, so it still counts.
        EXPECT_EQ(device.livePipelines(), pipelines + 3);
    }
    device.completeFrames();
    ASSERT_TRUE(device.beginFrame().has_value());
    ASSERT_TRUE(device.endFrame().has_value());
    EXPECT_EQ(device.livePipelines(), pipelines);
    EXPECT_EQ(device.liveShaders(), shaders);
}

TEST_F(RendererTest, CreateMakesADepthSpritePipelineIdenticalButForItsDepthState)
{
    ForwardingDevice forwarding(device);
    const auto created = Renderer::create(forwarding, opaqueDepth());
    ASSERT_TRUE(created.has_value());
    ASSERT_EQ(forwarding.pipelineDescriptions.size(), 2u);
    const GraphicsPipelineDescription &plain = forwarding.pipelineDescriptions[0];
    const GraphicsPipelineDescription &depth = forwarding.pipelineDescriptions[1];

    EXPECT_EQ(plain.depth, DepthState{});
    EXPECT_EQ(depth.depth, (DepthState{true, false, CompareOp::Always}));

    EXPECT_EQ(depth.vertex.shader, plain.vertex.shader);
    EXPECT_EQ(depth.vertex.entryPoint, plain.vertex.entryPoint);
    EXPECT_EQ(depth.fragment.shader, plain.fragment.shader);
    EXPECT_EQ(depth.fragment.entryPoint, plain.fragment.entryPoint);
    ASSERT_EQ(depth.bindings.size(), plain.bindings.size());
    for (size_t i = 0; i < plain.bindings.size(); ++i)
    {
        EXPECT_EQ(depth.bindings[i].binding, plain.bindings[i].binding);
        EXPECT_EQ(depth.bindings[i].stride, plain.bindings[i].stride);
        EXPECT_EQ(depth.bindings[i].perInstance, plain.bindings[i].perInstance);
    }
    ASSERT_EQ(depth.attributes.size(), plain.attributes.size());
    for (size_t i = 0; i < plain.attributes.size(); ++i)
    {
        EXPECT_EQ(depth.attributes[i].location, plain.attributes[i].location);
        EXPECT_EQ(depth.attributes[i].binding, plain.attributes[i].binding);
        EXPECT_EQ(depth.attributes[i].format, plain.attributes[i].format);
        EXPECT_EQ(depth.attributes[i].offset, plain.attributes[i].offset);
    }
    EXPECT_EQ(depth.topology, plain.topology);
    EXPECT_EQ(depth.cull, plain.cull);
    EXPECT_EQ(depth.frontFace, plain.frontFace);
    EXPECT_EQ(depth.polygonMode, plain.polygonMode);
    EXPECT_EQ(depth.blend, plain.blend);
    EXPECT_EQ(depth.groups, plain.groups);
    EXPECT_EQ(depth.pushConstantSize, plain.pushConstantSize);
}

TEST_F(RendererTest, CreateReturnsTheDepthSpritePipelineErrorAndLeavesNothingItCreatedLive)
{
    ForwardingDevice forwarding(device);
    forwarding.pipelinesAllowed = 1;
    const size_t pipelines = device.livePipelines();
    const size_t shaders = device.liveShaders();

    const auto created = Renderer::create(forwarding, opaqueDepth());
    ASSERT_FALSE(created.has_value());
    EXPECT_EQ(created.error().code, ngen::ErrorCode::DeviceLost);
    EXPECT_EQ(created.error().message, "createPipeline failed for the test");
    EXPECT_EQ(forwarding.createdPipelines.size(), 1u); // the first sprite pipeline was made before the failure

    device.completeFrames();
    ASSERT_TRUE(device.beginFrame().has_value());
    ASSERT_TRUE(device.endFrame().has_value());
    EXPECT_EQ(device.livePipelines(), pipelines);
    EXPECT_EQ(device.liveShaders(), shaders);
}

TEST_F(RendererTest, RenderEndsTheFrameFreesWhatItMadeAndReturnsTheErrorWhenTheCameraGroupOrASpriteResourceFails)
{
    enum class Failure
    {
        CreateBuffer,
        WriteBuffer,
        CreateBindGroup,
        SpriteInstanceBuffer,
    };
    for (const Failure failure :
         {Failure::CreateBuffer, Failure::WriteBuffer, Failure::CreateBindGroup, Failure::SpriteInstanceBuffer})
    {
        SCOPED_TRACE(static_cast<int>(failure));
        // Frees what the previous round's renderer and materials left waiting, so the counts below are this round's.
        device.completeFrames();
        ASSERT_TRUE(device.beginFrame().has_value());
        ASSERT_TRUE(device.endFrame().has_value());
        ForwardingDevice forwarding(device);
        auto created = Renderer::create(forwarding, opaqueDepth());
        ASSERT_TRUE(created.has_value());
        const MaterialHandle m = makeMaterial(**created);
        forwarding.forgetResourceCalls();
        const BufferHandle v = makeBuffer();
        const BufferHandle i = makeIndexBuffer();
        const TextureHandle t = makeTexture();
        const SamplerHandle s = makeSampler();
        const size_t buffers = device.liveBuffers();
        const size_t groups = device.liveBindGroups();

        // The frame group (two buffers, two writes, one group) is made first and succeeds; then the camera group's
        // call fails, or, once the camera group exists, the sprites' instance buffer does.
        switch (failure)
        {
        case Failure::CreateBuffer:
            forwarding.buffersAllowed = 2;
            break;
        case Failure::WriteBuffer:
            forwarding.writesAllowed = 2;
            break;
        case Failure::CreateBindGroup:
            forwarding.bindGroupsAllowed = 1;
            break;
        case Failure::SpriteInstanceBuffer:
            forwarding.buffersAllowed = 3;
            break;
        }
        RenderList list;
        list.setCamera((*created)->stage("Opaque").value(), camera());
        list.add(mesh("Opaque", m, v, i));
        list.add(sprite("UI", t, s));
        const auto result = (*created)->render(list);
        ASSERT_FALSE(result.has_value());
        EXPECT_EQ(result.error().code, ngen::ErrorCode::DeviceLost);
        // The sprites' resources come after the camera group: when the camera group fails, no instance buffer was
        // attempted; when the instance buffer fails, the frame and camera groups and the sprite's group were made.
        EXPECT_EQ(forwarding.bufferDescriptions.size(), failure == Failure::CreateBuffer ? 2u : 3u);
        if (failure == Failure::SpriteInstanceBuffer)
        {
            EXPECT_EQ(forwarding.bindGroupsCreated, 3u);
            EXPECT_EQ(result.error().message, "createBuffer failed for the test");
        }

        // The frame was ended, so the device can begin another, and what was made for it is freed once it finishes.
        forwarding.buffersAllowed = SIZE_MAX;
        forwarding.writesAllowed = SIZE_MAX;
        forwarding.bindGroupsAllowed = SIZE_MAX;
        EXPECT_EQ((*created)->render(RenderList{}).value_or(FrameResult::Skipped), FrameResult::Presented);
        device.completeFrames();
        ASSERT_TRUE(device.beginFrame().has_value());
        ASSERT_TRUE(device.endFrame().has_value());
        EXPECT_EQ(device.liveBuffers(), buffers);
        EXPECT_EQ(device.liveBindGroups(), groups);
    }
}

namespace
{
    // A point light at (1, 2, 3) with the default colour and range, which packLightPool accepts.
    PointLight somePointLight()
    {
        PointLight light;
        light.position = {1, 2, 3};
        return light;
    }

    // The elements of a view whose rotation is a quarter turn about z and whose translation is (1, 2, 3): R is
    // [[0, -1, 0], [1, 0, 0], [0, 0, 1]], so the camera's position -Rᵀ·t is (-2, 1, -3), where -R * t would be
    // (2, -1, -3).
    Matrix4 quarterTurnView()
    {
        return {0, 1, 0, 0, -1, 0, 0, 0, 0, 0, 1, 0, 1, 2, 3, 1};
    }
} // namespace

TEST_F(RendererTest, RenderListHoldsAmbientAndLightsInOrderAndClearResetsThem)
{
    RenderList list;
    EXPECT_EQ(list.ambient(), (std::array<float, 3>{0, 0, 0}));
    EXPECT_TRUE(list.lights().empty());

    list.setAmbient({0.1f, 0.2f, 0.3f});
    EXPECT_EQ(list.addLight(DirectionalLight{}), 0u);
    EXPECT_EQ(list.addLight(somePointLight()), 1u);
    EXPECT_EQ(list.ambient(), (std::array<float, 3>{0.1f, 0.2f, 0.3f}));
    ASSERT_EQ(list.lights().size(), 2u);
    EXPECT_TRUE(std::holds_alternative<DirectionalLight>(list.lights()[0]));
    EXPECT_TRUE(std::holds_alternative<PointLight>(list.lights()[1]));

    list.clear();
    EXPECT_EQ(list.ambient(), (std::array<float, 3>{0, 0, 0}));
    EXPECT_TRUE(list.lights().empty());
    EXPECT_EQ(list.addLight(DirectionalLight{}), 0u);
}

TEST_F(RendererTest, RenderUploadsThePackedLightPoolAndPushesTheMeshItemsPackedLightSet)
{
    ForwardingDevice forwarding(device);
    auto created = Renderer::create(forwarding, opaqueDepth());
    ASSERT_TRUE(created.has_value());
    const MaterialHandle m = makeMaterial(**created);
    forwarding.forgetResourceCalls();

    RenderList list;
    list.setAmbient({0.1f, 0.2f, 0.3f});
    list.setCamera((*created)->stage("Opaque").value(), camera());
    const uint32_t point = list.addLight(somePointLight());
    MeshItem lit = mesh("Opaque", m, makeBuffer(), makeIndexBuffer());
    lit.lights.count = 1;
    lit.lights.indices[0] = point;
    list.add(lit);
    ASSERT_TRUE((*created)->render(list).has_value());

    const auto expectedPool = packLightPool({0.1f, 0.2f, 0.3f}, list.lights());
    ASSERT_TRUE(expectedPool.has_value());
    ASSERT_EQ(forwarding.bufferDescriptions.size(), 3u);
    EXPECT_EQ(forwarding.bufferDescriptions[1].size, 8224u);
    EXPECT_EQ(forwarding.bufferWrites[1], *expectedPool);

    // Uints (1, 0, 0, 0), (0, 0, 0, 0), (0, 0, 0, 0) follow the world matrix.
    const std::vector<PushConstantsCommand> pushes = commandsOf<PushConstantsCommand>(onlyFrame());
    ASSERT_EQ(pushes.size(), 1u);
    EXPECT_EQ(pushes[0].data, meshPushBytes(counting(33), {1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0}));
}

TEST_F(RendererTest, RenderPushesEachMeshItemsOwnLightSet)
{
    auto created = Renderer::create(device, opaqueDepth());
    ASSERT_TRUE(created.has_value());
    renderer = std::move(*created);
    const MaterialHandle m = makeMaterial(*renderer);

    RenderList list;
    list.setCamera(renderer->stage("Opaque").value(), camera());
    list.addLight(DirectionalLight{});
    list.addLight(somePointLight());
    MeshItem first = mesh("Opaque", m, makeBuffer(), makeIndexBuffer());
    first.lights.count = 2;
    first.lights.indices = {1, 0};
    MeshItem second = mesh("Opaque", m, makeBuffer(), makeIndexBuffer());
    second.world = counting(100);
    second.lights.count = 1;
    second.lights.indices = {1};
    list.add(first);
    list.add(second);
    ASSERT_TRUE(renderer->render(list).has_value());

    const std::vector<PushConstantsCommand> pushes = commandsOf<PushConstantsCommand>(onlyFrame());
    ASSERT_EQ(pushes.size(), 2u);
    EXPECT_EQ(pushes[0].data, meshPushBytes(counting(33), {2, 0, 0, 0, 1, 0, 0, 0, 0, 0, 0, 0}));
    EXPECT_EQ(pushes[1].data, meshPushBytes(counting(100), {1, 0, 0, 0, 1, 0, 0, 0, 0, 0, 0, 0}));
}

TEST_F(RendererTest, RenderUploadsAnEmptyPoolOfCountZeroWhenTheListHasNoLights)
{
    ForwardingDevice forwarding(device);
    auto created = Renderer::create(forwarding, RendererConfiguration{});
    ASSERT_TRUE(created.has_value());
    RenderList list;
    list.add(item("Opaque", makePipeline(), makeBuffer(), 3));
    forwarding.forgetResourceCalls();
    ASSERT_TRUE((*created)->render(list).has_value());

    const auto emptyPool = packLightPool({0, 0, 0}, {});
    ASSERT_EQ(forwarding.bufferWrites.size(), 2u);
    EXPECT_EQ(forwarding.bufferWrites[1], *emptyPool);
    EXPECT_EQ(forwarding.bufferWrites[1].size(), kLightPoolBytes);
    // Every frame group has both bindings, the rotation's buffer at 0 and the pool's at 1.
    ASSERT_EQ(forwarding.bindGroupDescriptions.size(), 1u);
    const auto &entries = forwarding.bindGroupDescriptions[0].entries;
    ASSERT_EQ(entries.size(), 2u);
    EXPECT_EQ(entries[0].binding, 0u);
    EXPECT_EQ(entries[1].binding, 1u);
    EXPECT_NE(entries[0].resource, entries[1].resource);
}

TEST_F(RendererTest, RenderNamesTheMeshItemAndBeginsNoFrameWhenItsLightsNameALightPastThePool)
{
    const MaterialHandle m = makeMaterial(*renderer, false);
    RenderList list;
    list.setCamera(renderer->stage("Opaque").value(), camera());
    list.addLight(somePointLight());
    MeshItem item = mesh("Opaque", m, makeBuffer(), makeIndexBuffer());
    item.lights.count = 1;
    item.lights.indices[0] = 1;
    list.add(item);

    const auto result = renderer->render(list);
    ASSERT_FALSE(result.has_value());
    EXPECT_EQ(result.error().code, ngen::ErrorCode::InvalidArgument);
    EXPECT_TRUE(mentions(result.error(), "mesh item 0")) << result.error().message;
    EXPECT_TRUE(device.frames().empty());
    EXPECT_EQ(renderer->render(RenderList{}).value_or(FrameResult::Skipped), FrameResult::Presented);
}

TEST_F(RendererTest, RenderNamesTheLightAndBeginsNoFrameWhenAPointLightHasNoRange)
{
    RenderList list;
    PointLight light = somePointLight();
    light.range = 0;
    list.addLight(light);

    const auto result = renderer->render(list);
    ASSERT_FALSE(result.has_value());
    EXPECT_EQ(result.error().code, ngen::ErrorCode::InvalidArgument);
    EXPECT_TRUE(mentions(result.error(), "light 0")) << result.error().message;
    EXPECT_TRUE(device.frames().empty());
}

TEST_F(RendererTest, RenderReturnsPackLightPoolsErrorAndBeginsNoFrameWhenTheListHas257Lights)
{
    RenderList list;
    for (size_t i = 0; i < kMaxLights + 1; ++i)
    {
        list.addLight(somePointLight());
    }

    const auto expected = packLightPool(list.ambient(), list.lights());
    ASSERT_FALSE(expected.has_value());
    const auto result = renderer->render(list);
    ASSERT_FALSE(result.has_value());
    EXPECT_EQ(result.error().code, ngen::ErrorCode::InvalidArgument);
    EXPECT_EQ(result.error().message, expected.error().message);
    EXPECT_TRUE(device.frames().empty());
}

TEST_F(RendererTest, RenderWritesTheCamerasWorldPositionFromItsViewsInverseRigidTransform)
{
    ForwardingDevice forwarding(device);
    auto created = Renderer::create(forwarding, opaqueDepth());
    ASSERT_TRUE(created.has_value());
    const MaterialHandle m = makeMaterial(**created);
    forwarding.forgetResourceCalls();

    RenderList list;
    list.setCamera((*created)->stage("Opaque").value(), {quarterTurnView(), counting(17)});
    list.add(mesh("Opaque", m, makeBuffer(), makeIndexBuffer()));
    ASSERT_TRUE((*created)->render(list).has_value());

    ASSERT_EQ(forwarding.bufferWrites.size(), 3u);
    const std::vector<float> block = floatsOf(forwarding.bufferWrites[2]);
    ASSERT_EQ(block.size(), 36u);
    EXPECT_EQ(std::vector<float>(block.begin() + 32, block.end()), (std::vector<float>{-2, 1, -3, 1}));
}

TEST_F(RendererTest, RenderFreesTheFrameGroupsFirstBufferWhenItsLightPoolBufferFailsAndFreesBothWhenItIsNotWritten)
{
    for (const bool failWrite : {false, true})
    {
        SCOPED_TRACE(failWrite);
        device.completeFrames();
        ASSERT_TRUE(device.beginFrame().has_value());
        ASSERT_TRUE(device.endFrame().has_value());
        ForwardingDevice forwarding(device);
        auto created = Renderer::create(forwarding, RendererConfiguration{});
        ASSERT_TRUE(created.has_value());
        RenderList list;
        list.add(item("Opaque", makePipeline(), makeBuffer(), 3));
        const size_t buffers = device.liveBuffers();
        const size_t groups = device.liveBindGroups();

        // The rotation's buffer is made and written; then the pool's buffer, or its write, fails.
        if (failWrite)
        {
            forwarding.writesAllowed = 1;
        }
        else
        {
            forwarding.buffersAllowed = 1;
        }
        const auto result = (*created)->render(list);
        ASSERT_FALSE(result.has_value());
        EXPECT_EQ(forwarding.bufferDescriptions.size(), failWrite ? 2u : 1u);

        forwarding.buffersAllowed = SIZE_MAX;
        forwarding.writesAllowed = SIZE_MAX;
        EXPECT_EQ((*created)->render(RenderList{}).value_or(FrameResult::Skipped), FrameResult::Presented);
        device.completeFrames();
        ASSERT_TRUE(device.beginFrame().has_value());
        ASSERT_TRUE(device.endFrame().has_value());
        EXPECT_EQ(device.liveBuffers(), buffers);
        EXPECT_EQ(device.liveBindGroups(), groups);
    }
}

TEST_F(RendererTest, ForwardingDeviceRecordsAndCountsOnlyWhatTheInnerDeviceCreated)
{
    ForwardingDevice forwarding(device);

    // The inner device refuses a zero-size buffer: it is not recorded, and does not use up the limit.
    forwarding.buffersAllowed = 1;
    EXPECT_FALSE(forwarding.createBuffer(BufferDescription{.size = 0, .usage = BufferUsage::Uniform}).has_value());
    EXPECT_TRUE(forwarding.bufferDescriptions.empty());
    const auto buffer = forwarding.createBuffer(BufferDescription{.size = 16, .usage = BufferUsage::Uniform});
    ASSERT_TRUE(buffer.has_value());
    ASSERT_EQ(forwarding.bufferDescriptions.size(), 1u);
    EXPECT_EQ(forwarding.bufferDescriptions[0].size, 16u);
    EXPECT_FALSE(forwarding.createBuffer(BufferDescription{.size = 16, .usage = BufferUsage::Uniform}).has_value());
    EXPECT_EQ(forwarding.bufferDescriptions.size(), 1u);

    // A bind group the inner device refuses (binding 0 is not in the empty layout) is not counted; one the limit
    // refuses is not counted either.
    forwarding.bindGroupsAllowed = 1;
    const BindGroupDescription refused{.layout = {}, .entries = {BindGroupEntry{.binding = 0, .resource = *buffer}}};
    EXPECT_FALSE(forwarding.createBindGroup(refused).has_value());
    EXPECT_EQ(forwarding.bindGroupsCreated, 0u);
    EXPECT_TRUE(forwarding.bindGroupDescriptions.empty());
    const auto group = forwarding.createBindGroup(BindGroupDescription{});
    ASSERT_TRUE(group.has_value());
    EXPECT_EQ(forwarding.bindGroupsCreated, 1u);
    EXPECT_FALSE(forwarding.createBindGroup(BindGroupDescription{}).has_value());
    EXPECT_EQ(forwarding.bindGroupsCreated, 1u);

    forwarding.destroy(*group);
    forwarding.destroy(*buffer);
}
