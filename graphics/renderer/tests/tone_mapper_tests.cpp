// Spec: tone-mapper. Behaviour changes go through it.
// The tone mapper against a FakeDevice: what it creates, its draw items, and that it leaves nothing behind.
#include "allocation_counter.h"
#include "renderer_test_fixture.h"

#include <ngen/renderer/tone_mapper.h>

#include <optional>
#include <type_traits>

using namespace ngen::renderer;
using namespace ngen::renderer::tests;
using namespace ngen::rhi;

static_assert(!std::is_copy_constructible_v<ToneMapper>);
static_assert(!std::is_copy_assignable_v<ToneMapper>);
static_assert(std::is_nothrow_move_constructible_v<ToneMapper>);
static_assert(std::is_nothrow_move_assignable_v<ToneMapper>);

namespace
{
    struct Live
    {
        size_t shaders;
        size_t pipelines;
        size_t samplers;

        bool operator==(const Live &) const = default;
    };

    class ToneMapperTest : public RendererTest
    {
    protected:
        [[nodiscard]] Live live() const
        {
            return {device.liveShaders(), device.livePipelines(), device.liveSamplers()};
        }

        [[nodiscard]] StageId postProcess() const
        {
            return renderer->stage("PostProcess").value();
        }

        ForwardingDevice forwarding{device};
    };

    [[nodiscard]] std::vector<std::byte> areaBytes(const std::array<float, 4> &area)
    {
        const auto bytes = std::as_bytes(std::span(area));
        return {bytes.begin(), bytes.end()};
    }
} // namespace

TEST_F(ToneMapperTest, CreateMakesAPipelineForTheSwapChainAndALinearClampedSampler)
{
    const auto mapper = ToneMapper::create(forwarding);
    ASSERT_TRUE(mapper.has_value()) << mapper.error().message;

    ASSERT_EQ(forwarding.pipelineDescriptions.size(), 1u);
    const GraphicsPipelineDescription &pipeline = forwarding.pipelineDescriptions.front();
    EXPECT_EQ(pipeline.vertex.entryPoint, "vertexMain");
    EXPECT_EQ(pipeline.fragment.entryPoint, "fragmentMain");
    EXPECT_EQ(pipeline.groups[static_cast<size_t>(BindingSlot::Frame)], Renderer::frameGroupLayout());
    EXPECT_EQ(pipeline.groups[static_cast<size_t>(BindingSlot::Pass)], BindGroupLayout{});
    EXPECT_EQ(pipeline.groups[static_cast<size_t>(BindingSlot::Material)],
              (BindGroupLayout{{{0, BindingKind::Sampler}, {1, BindingKind::SampledTexture}}}));
    EXPECT_EQ(pipeline.pushConstantSize, 16u);
    EXPECT_TRUE(pipeline.bindings.empty());
    EXPECT_TRUE(pipeline.attributes.empty());
    EXPECT_EQ(pipeline.topology, Topology::TriangleStrip);
    EXPECT_EQ(pipeline.blend, BlendMode::Opaque);
    EXPECT_EQ(pipeline.cull, CullMode::None);
    EXPECT_EQ(pipeline.depth, DepthState{});
    EXPECT_EQ(pipeline.targets, std::vector<PipelineTarget>{SwapChainTarget{}});

    ASSERT_EQ(forwarding.samplerDescriptions.size(), 1u);
    const SamplerDescription &sampler = forwarding.samplerDescriptions.front();
    EXPECT_EQ(sampler.minFilter, Filter::Linear);
    EXPECT_EQ(sampler.magFilter, Filter::Linear);
    EXPECT_EQ(sampler.addressU, AddressMode::ClampToEdge);
    EXPECT_EQ(sampler.addressV, AddressMode::ClampToEdge);
}

TEST_F(ToneMapperTest, CreateMakesThePipelineForTheTargetsGiven)
{
    const std::vector<PipelineTarget> targets{TextureTarget{TextureFormat::R8G8B8A8Unorm, 4},
                                              TextureTarget{TextureFormat::R16G16B16A16Float, 1}, SwapChainTarget{}};
    const auto mapper = ToneMapper::create(forwarding, targets);
    ASSERT_TRUE(mapper.has_value()) << mapper.error().message;
    ASSERT_EQ(forwarding.pipelineDescriptions.size(), 1u);
    EXPECT_EQ(forwarding.pipelineDescriptions.front().targets, targets);
}

TEST_F(ToneMapperTest, CreateRefusesAnSrgbTextureTargetNamingTargets)
{
    const Live before = live();
    const auto mapper = ToneMapper::create(
        forwarding, {SwapChainTarget{}, TextureTarget{TextureFormat::R8G8B8A8Srgb, 1}});
    ASSERT_FALSE(mapper.has_value());
    EXPECT_EQ(mapper.error().code, ngen::ErrorCode::InvalidArgument);
    EXPECT_TRUE(mentions(mapper.error(), "targets")) << mapper.error().message;
    finishFrames();
    EXPECT_EQ(live(), before);
}

TEST_F(ToneMapperTest, CreateReturnsTheDevicesErrorAndLeavesNothingLiveWhicheverCreationFails)
{
    struct Case
    {
        bool ForwardingDevice::*fail;
        const char *message;
    };
    const std::vector<Case> cases{
        {&ForwardingDevice::failCreateShader, "createShader failed for the test"},
        {&ForwardingDevice::failCreatePipeline, "createPipeline failed for the test"},
        {&ForwardingDevice::failCreateSampler, "createSampler failed for the test"},
    };
    finishFrames();
    const Live before = live();
    for (const Case &current : cases)
    {
        SCOPED_TRACE(current.message);
        ForwardingDevice failing(device);
        failing.*current.fail = true;
        const auto mapper = ToneMapper::create(failing);
        ASSERT_FALSE(mapper.has_value());
        EXPECT_EQ(mapper.error().code, ngen::ErrorCode::DeviceLost);
        EXPECT_EQ(mapper.error().message, current.message);
        finishFrames();
        EXPECT_EQ(live(), before);
    }
}

TEST_F(ToneMapperTest, DestroyingItDestroysItsShaderPipelineAndSampler)
{
    finishFrames();
    const Live before = live();
    {
        const auto mapper = ToneMapper::create(device);
        ASSERT_TRUE(mapper.has_value());
        EXPECT_EQ(live(), (Live{before.shaders + 1, before.pipelines + 1, before.samplers + 1}));
    }
    finishFrames();
    EXPECT_EQ(live(), before);
}

TEST_F(ToneMapperTest, AMovedFromOneOwnsNothingAndTheOneMovedToDestroysAll)
{
    finishFrames();
    const Live before = live();
    const Live one{before.shaders + 1, before.pipelines + 1, before.samplers + 1};
    {
        std::optional<ToneMapper> source = ToneMapper::create(device).value();
        std::optional<ToneMapper> constructed = std::move(*source);
        source.reset();
        finishFrames();
        EXPECT_EQ(live(), one);

        // Assigning to one that holds resources of its own destroys them.
        std::optional<ToneMapper> assigned = ToneMapper::create(device).value();
        *assigned = std::move(*constructed);
        constructed.reset();
        finishFrames();
        EXPECT_EQ(live(), one);
    }
    finishFrames();
    EXPECT_EQ(live(), before);
}

TEST_F(ToneMapperTest, CreateGroupNamesTheSamplerAndTheTextureAndTheCallerOwnsTheGroup)
{
    const TextureHandle texture = makeTexture();
    const size_t groups = device.liveBindGroups();
    {
        const auto mapper = ToneMapper::create(forwarding);
        ASSERT_TRUE(mapper.has_value());
        const auto group = mapper->createGroup(texture);
        ASSERT_TRUE(group.has_value()) << group.error().message;

        ASSERT_EQ(forwarding.bindGroupDescriptions.size(), 1u);
        const BindGroupDescription &made = forwarding.bindGroupDescriptions.front();
        ASSERT_EQ(made.entries.size(), 2u);
        EXPECT_EQ(made.entries[0].binding, 0u);
        EXPECT_TRUE(std::holds_alternative<SamplerHandle>(made.entries[0].resource));
        EXPECT_EQ(made.entries[1].binding, 1u);
        EXPECT_EQ(std::get<TextureHandle>(made.entries[1].resource), texture);
    }
    finishFrames();
    EXPECT_EQ(device.liveBindGroups(), groups + 1);
}

TEST_F(ToneMapperTest, CreateGroupReturnsTheDevicesError)
{
    const auto mapper = ToneMapper::create(forwarding);
    ASSERT_TRUE(mapper.has_value());
    forwarding.bindGroupsAllowed = 0;
    const auto group = mapper->createGroup(makeTexture());
    ASSERT_FALSE(group.has_value());
    EXPECT_EQ(group.error().message, "createBindGroup failed for the test");
}

TEST_F(ToneMapperTest, ItemIsAFourVertexDrawOfTheGroupWithTheAreaAsItsPushConstants)
{
    const auto mapper = ToneMapper::create(forwarding);
    ASSERT_TRUE(mapper.has_value());
    const BindGroupHandle group = mapper->createGroup(makeTexture()).value();
    FrameConstants constants(64);

    const auto whole = mapper->item(postProcess(), group, constants);
    const auto part = mapper->item(postProcess(), group, constants, {0.25f, 0.5f, 0.125f, 0.0625f});
    ASSERT_TRUE(whole.has_value() && part.has_value());

    EXPECT_EQ(whole->stage, postProcess());
    EXPECT_EQ(whole->pipeline, forwarding.createdPipelines.front());
    EXPECT_EQ(whole->group, group);
    EXPECT_EQ(whole->vertexCount, 4u);
    EXPECT_EQ(whole->instanceCount, 1u);
    EXPECT_EQ(whole->firstVertex, 0u);
    EXPECT_EQ(whole->firstInstance, 0u);
    for (const VertexBufferBinding &buffer : whole->vertexBuffers)
    {
        EXPECT_TRUE(buffer.buffer.isNull());
    }
    const auto wholeArea = constants.bytes(whole->pushConstants).value();
    EXPECT_EQ((std::vector<std::byte>(wholeArea.begin(), wholeArea.end())), areaBytes({0, 0, 1, 1}));
    const auto partArea = constants.bytes(part->pushConstants).value();
    EXPECT_EQ((std::vector<std::byte>(partArea.begin(), partArea.end())), areaBytes({0.25f, 0.5f, 0.125f, 0.0625f}));
}

TEST_F(ToneMapperTest, ItemAllocatesNothing)
{
    const auto mapper = ToneMapper::create(device);
    ASSERT_TRUE(mapper.has_value());
    const BindGroupHandle group = mapper->createGroup(makeTexture()).value();
    FrameConstants constants(16);
    const StageId stage = postProcess();

    ASSERT_EQ(allocationsDuring([] { ::operator delete(::operator new(1)); }), 1u);
    bool made = false;
    EXPECT_EQ(allocationsDuring([&] { made = mapper->item(stage, group, constants).has_value(); }), 0u);
    EXPECT_TRUE(made);
}

TEST_F(ToneMapperTest, ItemReturnsInvalidArgumentWhenUnder16BytesAreLeft)
{
    const auto mapper = ToneMapper::create(device);
    ASSERT_TRUE(mapper.has_value());
    const BindGroupHandle group = mapper->createGroup(makeTexture()).value();
    FrameConstants constants(31);
    ASSERT_TRUE(mapper->item(postProcess(), group, constants).has_value());

    const auto refused = mapper->item(postProcess(), group, constants);
    ASSERT_FALSE(refused.has_value());
    EXPECT_EQ(refused.error().code, ngen::ErrorCode::InvalidArgument);
    EXPECT_EQ(constants.used(), 16u);
}

TEST_F(ToneMapperTest, AFrameOfTwoItemsBindsThePipelineOnceAndDrawsEachWithItsGroupAndArea)
{
    const auto mapper = ToneMapper::create(forwarding);
    ASSERT_TRUE(mapper.has_value());
    const BindGroupHandle first = mapper->createGroup(makeTexture()).value();
    const BindGroupHandle second = mapper->createGroup(makeTexture()).value();

    RenderList list;
    list.add(mapper->item(postProcess(), first, renderer->frameConstants(), {0, 0, 0.5f, 1}).value());
    list.add(mapper->item(postProcess(), second, renderer->frameConstants(), {0.5f, 0, 0.5f, 1}).value());
    ASSERT_TRUE(renderer->render(list).has_value());

    const PipelineHandle pipeline = forwarding.createdPipelines.front();
    const BindGroupHandle frameGroup = frameGroupIn(onlyFrame());
    EXPECT_FALSE(frameGroup.isNull());
    const std::vector<RecordedCommand> expected{
        kInitial,
        BeginRenderingCommand{kClear},
        BindPipelineCommand{pipeline},
        BindGroupCommand{BindingSlot::Frame, frameGroup},
        BindGroupCommand{BindingSlot::Material, first},
        PushConstantsCommand{areaBytes({0, 0, 0.5f, 1})},
        DrawCommand{4, 1, 0, 0},
        BindGroupCommand{BindingSlot::Material, second},
        PushConstantsCommand{areaBytes({0.5f, 0, 0.5f, 1})},
        DrawCommand{4, 1, 0, 0},
        EndRenderingCommand{},
    };
    EXPECT_EQ(onlyFrame(), expected);
}
