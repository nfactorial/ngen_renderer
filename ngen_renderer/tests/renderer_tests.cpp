// Spec: renderer. Behaviour changes go through it.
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

namespace
{
    const std::array<std::byte, 4> kBytecode{};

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

        PipelineHandle makePipeline()
        {
            GraphicsPipelineDescription description;
            description.vertex = {device.createShader(ShaderDescription{kBytecode}).value(), "main"};
            description.fragment = {device.createShader(ShaderDescription{kBytecode}).value(), "main"};
            description.bindings = {{0, 12}};
            description.attributes = {{0, 0, Format::R32G32B32Float, 0}};
            description.groups[static_cast<size_t>(BindingSlot::Frame)] = Renderer::frameGroupLayout();
            return device.createPipeline(description).value();
        }

        BufferHandle makeBuffer()
        {
            return device.createBuffer(BufferDescription{64, BufferUsage::Vertex}).value();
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


    // Forwards to a FakeDevice, recording what the renderer asks of it and failing the calls a test switches on.
    // A failing call returns DeviceLost and does not reach the FakeDevice.
    class ForwardingDevice final : public Device
    {
    public:
        explicit ForwardingDevice(FakeDevice &inner) : inner_(inner) {}

        bool failCreateShader = false;
        bool failCreatePipeline = false;
        bool failCreateBuffer = false;
        bool failEndFrame = false;
        bool failWriteBuffer = false;
        // createBuffer / createBindGroup fail once this many have succeeded, so a test can reach the second one.
        size_t buffersAllowed = SIZE_MAX;
        size_t bindGroupsAllowed = SIZE_MAX;

        std::optional<GraphicsPipelineDescription> lastPipeline;
        std::vector<BufferDescription> bufferDescriptions;
        std::vector<std::vector<std::byte>> bufferWrites;
        size_t bindGroupsCreated = 0;

        static ngen::Error lost(const char *const what)
        {
            return ngen::makeError(ngen::ErrorCode::DeviceLost, what);
        }

        std::expected<BufferHandle, ngen::Error> createBuffer(const BufferDescription &d) override
        {
            if (failCreateBuffer || bufferDescriptions.size() >= buffersAllowed)
            {
                return std::unexpected(lost("createBuffer failed for the test"));
            }
            bufferDescriptions.push_back(d);
            return inner_.createBuffer(d);
        }
        std::expected<void, ngen::Error> writeBuffer(const BufferHandle b, const uint64_t offset,
                                                     const std::span<const std::byte> data) override
        {
            if (failWriteBuffer)
            {
                return std::unexpected(lost("writeBuffer failed for the test"));
            }
            bufferWrites.emplace_back(data.begin(), data.end());
            return inner_.writeBuffer(b, offset, data);
        }
        std::expected<ShaderHandle, ngen::Error> createShader(const ShaderDescription &d) override
        {
            if (failCreateShader)
            {
                return std::unexpected(lost("createShader failed for the test"));
            }
            return inner_.createShader(d);
        }
        std::expected<PipelineHandle, ngen::Error> createPipeline(const GraphicsPipelineDescription &d) override
        {
            if (failCreatePipeline)
            {
                return std::unexpected(lost("createPipeline failed for the test"));
            }
            lastPipeline = d;
            return inner_.createPipeline(d);
        }
        std::expected<TextureHandle, ngen::Error> createTexture(const TextureDescription &d) override
        {
            return inner_.createTexture(d);
        }
        std::expected<void, ngen::Error> writeTexture(const TextureHandle t,
                                                      const std::span<const std::byte> pixels) override
        {
            return inner_.writeTexture(t, pixels);
        }
        std::expected<SamplerHandle, ngen::Error> createSampler(const SamplerDescription &d) override
        {
            return inner_.createSampler(d);
        }
        std::expected<BindGroupHandle, ngen::Error> createBindGroup(const BindGroupDescription &d) override
        {
            if (bindGroupsCreated++ >= bindGroupsAllowed)
            {
                return std::unexpected(lost("createBindGroup failed for the test"));
            }
            return inner_.createBindGroup(d);
        }
        void destroy(const BufferHandle h) override { inner_.destroy(h); }
        void destroy(const ShaderHandle h) override { inner_.destroy(h); }
        void destroy(const PipelineHandle h) override { inner_.destroy(h); }
        void destroy(const TextureHandle h) override { inner_.destroy(h); }
        void destroy(const SamplerHandle h) override { inner_.destroy(h); }
        void destroy(const BindGroupHandle h) override { inner_.destroy(h); }
        std::expected<void, ngen::Error> attachWindow(const NativeWindow &window, const PixelSize size) override
        {
            return inner_.attachWindow(window, size);
        }
        void onResized(const PixelSize size) override { inner_.onResized(size); }
        void onSuspended() override { inner_.onSuspended(); }
        std::expected<void, ngen::Error> onResumed(const NativeWindow &window, const PixelSize size) override
        {
            return inner_.onResumed(window, size);
        }
        std::expected<CommandList *, ngen::Error> beginFrame() override { return inner_.beginFrame(); }
        std::expected<void, ngen::Error> endFrame() override
        {
            if (failEndFrame)
            {
                return std::unexpected(lost("endFrame failed for the test"));
            }
            return inner_.endFrame();
        }
        PixelSize swapChainSize() const override { return inner_.swapChainSize(); }
        SurfaceTransform swapChainTransform() const override { return inner_.swapChainTransform(); }
        PixelSize swapChainWindowSize() const override { return inner_.swapChainWindowSize(); }
        DepthFormat depthFormat() const override { return inner_.depthFormat(); }
        void waitIdle() override { inner_.waitIdle(); }

    private:
        FakeDevice &inner_;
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
    const auto *begin = std::get_if<BeginRenderingCommand>(&device.frames().front()[1]);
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
    const auto *pipeline = std::get_if<BindPipelineCommand>(&frame[2]);
    const auto *instances = std::get_if<BindVertexBufferCommand>(&frame[4]);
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
    EXPECT_EQ(device.liveBuffers(), buffers + 2); // the instance buffer and the frame group's uniform buffer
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

    // The frame group's uniform buffer is created and written first, then the instance buffer.
    ASSERT_EQ(forwarding.bufferDescriptions.size(), 2u);
    EXPECT_EQ(forwarding.bufferDescriptions[1].size, 3u * 48u);
    EXPECT_EQ(forwarding.bufferDescriptions[1].usage, BufferUsage::Vertex);
    ASSERT_EQ(forwarding.bufferWrites.size(), 2u);
    const std::vector<float> data = floatsOf(forwarding.bufferWrites[1]);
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

    forwarding.buffersAllowed = 1; // the frame group's uniform buffer is made first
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

TEST_F(RendererTest, FrameGroupLayoutIsOneUniformBufferAtBindingZero)
{
    const BindGroupLayout expected{{{0, BindingKind::UniformBuffer}}};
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

    ASSERT_GE(forwarding.bufferDescriptions.size(), 1u);
    EXPECT_EQ(forwarding.bufferDescriptions[0].usage, BufferUsage::Uniform);
    EXPECT_EQ(forwarding.bufferDescriptions[0].size, 16u);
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
    EXPECT_EQ(device.liveBuffers(), buffersWithItem + 1); // in flight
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
