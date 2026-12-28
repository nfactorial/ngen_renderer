// Spec: renderer. Behaviour changes go through it.
#include "renderer_test_fixture.h"
#include "uncounted_device.h"

#include <algorithm>
#include <cstddef>
#include <vector>

using namespace ngen::renderer;
using namespace ngen::renderer::tests;
using namespace ngen::rhi;

namespace
{
    // The bytes of a sprite in an instance buffer.
    constexpr uint64_t kInstanceBytes = 48;

    // The only vertex buffer the frame binds, with its offset; a null one when there is not exactly one.
    BindVertexBufferCommand instancesIn(const std::vector<RecordedCommand> &frame)
    {
        const std::vector<BindVertexBufferCommand> bound = commandsOf<BindVertexBufferCommand>(frame);
        EXPECT_EQ(bound.size(), 1u);
        return bound.size() == 1 ? bound.front() : BindVertexBufferCommand{};
    }

    // The x of each of `count` sprites' positions, from the first the frame draws, as the buffer holds them now.
    std::vector<float> drawnPositions(const ForwardingDevice &forwarding, const BindVertexBufferCommand &instances,
                                      const uint64_t count)
    {
        const std::vector<float> data =
            floatsOf(forwarding.bytesIn({instances.buffer, instances.offset, count * kInstanceBytes}));
        std::vector<float> positions;
        for (size_t first = 0; first < data.size(); first += kInstanceBytes / sizeof(float))
        {
            positions.push_back(data[first]);
        }
        return positions;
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
    const std::vector<BindGroupHandle> groups = groupsAt(frame, BindingSlot::Material);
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
    // Each texture and sampler pair has a group of its own.
    const std::vector<BindGroupHandle> groups = groupsAt(onlyFrame(), BindingSlot::Material);
    ASSERT_EQ(groups.size(), 4u);
    EXPECT_NE(groups[0], groups[1]);
    EXPECT_NE(groups[1], groups[2]);
    EXPECT_NE(groups[2], groups[0]);
    EXPECT_EQ(groups[3], groups[0]);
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
    EXPECT_EQ(groupsAt(onlyFrame(), BindingSlot::Material).size(), 1u);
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

TEST_F(RendererTest, RenderKeepsTheGroupOfEachTextureAndSamplerUntilAFrameWithSpritesAfterTheTextureIsDestroyed)
{
    const TextureHandle t = makeTexture();
    const TextureHandle u = makeTexture();
    const SamplerHandle s = makeSampler();
    finishFrames();
    const size_t buffers = device.liveBuffers();
    const size_t groups = device.liveBindGroups();

    RenderList list;
    list.add(sprite("UI", t, s));
    list.add(sprite("UI", u, s));
    ASSERT_TRUE(renderer->render(list).has_value());
    const std::vector<BindGroupHandle> first = groupsAt(device.frames().back(), BindingSlot::Material);
    EXPECT_EQ(device.liveBuffers(), buffers);
    EXPECT_EQ(device.liveBindGroups(), groups + 2);

    ASSERT_TRUE(renderer->render(list).has_value());
    EXPECT_EQ(groupsAt(device.frames().back(), BindingSlot::Material), first);
    finishFrames();
    EXPECT_EQ(device.liveBuffers(), buffers);
    EXPECT_EQ(device.liveBindGroups(), groups + 2);

    // The frame before the texture is destroyed is still in flight when the next one releases its group.
    ASSERT_TRUE(renderer->render(list).has_value());
    device.destroy(t);
    RenderList other;
    other.add(sprite("UI", u, s));
    ASSERT_TRUE(renderer->render(other).has_value());
    EXPECT_EQ(groupsAt(device.frames().back(), BindingSlot::Material), std::vector<BindGroupHandle>{first[1]});
    EXPECT_EQ(device.liveBindGroups(), groups + 2);
    finishFrames();
    EXPECT_EQ(device.liveBindGroups(), groups + 1);
    EXPECT_EQ(device.liveBuffers(), buffers);
}

// The new texture takes the destroyed one's slot, so only the generation of its handle tells the two apart.
TEST_F(RendererTest, RenderDrawsANewTextureInADestroyedOnesSlotWithAGroupOfItsOwn)
{
    ForwardingDevice forwarding(device);
    auto created = Renderer::create(forwarding, RendererConfiguration{});
    ASSERT_TRUE(created.has_value());
    const SamplerHandle s = makeSampler();
    const TextureHandle old = makeTexture();
    RenderList list;
    list.add(sprite("UI", old, s));
    ASSERT_TRUE((*created)->render(list).has_value());
    device.destroy(old);
    const TextureHandle replacement = makeTexture();
    ASSERT_EQ(replacement.index, old.index);
    ASSERT_NE(replacement, old);
    forwarding.forgetResourceCalls();
    forwarding.destroyed.clear();

    list.clear();
    list.add(sprite("UI", replacement, s));
    ASSERT_TRUE((*created)->render(list).has_value());

    ASSERT_EQ(forwarding.bindGroupDescriptions.size(), 1u);
    EXPECT_EQ(forwarding.bindGroupDescriptions[0].entries[0].resource, BoundResource(replacement));
    EXPECT_EQ(groupsAt(device.frames().back(), BindingSlot::Material), forwarding.createdBindGroups);
    EXPECT_EQ(commandsOf<DrawCommand>(device.frames().back()).size(), 1u);
    // The old texture's group is destroyed, and nothing else.
    EXPECT_EQ(forwarding.destroyed, std::vector<Destroyed>{Destroyed::BindGroup});
    // TearDown checks that nothing was refused.
}

namespace
{
    // A renderer with a budget of 2 sprites, and so room for 2 kept groups, on a forwarding device.
    class RendererKeptGroupTest : public RendererTest
    {
    protected:
        RendererKeptGroupTest()
        {
            RendererConfiguration configuration;
            configuration.budget.sprites = 2;
            renderer = Renderer::create(forwarding, configuration).value();
            finishFrames();
        }

        // The renderer uses the forwarding device, which goes before the base's members do.
        ~RendererKeptGroupTest() override
        {
            renderer.reset();
        }

        // Draws a frame of one sprite of each texture, in that order, and gives how many groups it made.
        size_t groupsMadeBy(const std::vector<TextureHandle> &textures)
        {
            const size_t before = forwarding.bindGroupsCreated;
            EXPECT_EQ(renderer->render(listOf(textures)).value_or(FrameResult::Skipped), FrameResult::Presented);
            EXPECT_EQ(texturesDrawn(), textures);
            return forwarding.bindGroupsCreated - before;
        }

        // The same frame, which fails once its groups are made: its instances are not written.
        void failFrameOf(const std::vector<TextureHandle> &textures)
        {
            forwarding.writesAllowed = forwarding.bufferWrites.size() + 2; // the rotation and the light pool
            const auto result = renderer->render(listOf(textures));
            ASSERT_FALSE(result.has_value());
            EXPECT_EQ(result.error().message, "writeBuffer failed for the test");
            forwarding.writesAllowed = SIZE_MAX;
        }

        RenderList listOf(const std::vector<TextureHandle> &textures)
        {
            RenderList list;
            for (const TextureHandle texture : textures)
            {
                list.add(sprite(StageId{4}, texture, sampler));
            }
            return list;
        }

        // The texture of the group each draw of the last frame was made with.
        std::vector<TextureHandle> texturesDrawn() const
        {
            std::vector<TextureHandle> textures;
            for (const BindGroupHandle group : groupsAt(device.frames().back(), BindingSlot::Material))
            {
                const auto made = std::ranges::find(forwarding.createdBindGroups, group);
                const auto place = static_cast<size_t>(made - forwarding.createdBindGroups.begin());
                textures.push_back(
                    std::get<TextureHandle>(forwarding.bindGroupDescriptions.at(place).entries[0].resource));
            }
            return textures;
        }

        ForwardingDevice forwarding{device};
        const SamplerHandle sampler = makeSampler();
        const TextureHandle a = makeTexture();
        const TextureHandle b = makeTexture();
        const TextureHandle c = makeTexture();
    };
} // namespace

TEST_F(RendererKeptGroupTest, ANewPairsGroupTakesThePlaceOfTheOneDrawnLeastRecentlyOnceTheBudgetsSpritesAreKept)
{
    EXPECT_EQ(groupsMadeBy({a, b}), 2u);
    finishFrames();
    const size_t groups = device.liveBindGroups();
    EXPECT_EQ(groupsMadeBy({a}), 0u);
    EXPECT_EQ(groupsMadeBy({c}), 1u);
    EXPECT_EQ(groupsMadeBy({a}), 0u);
    finishFrames();
    EXPECT_EQ(device.liveBindGroups(), groups);
    EXPECT_EQ(groupsMadeBy({b}), 1u);
}

TEST_F(RendererKeptGroupTest, ANewPairTakesThePlaceOfNoneDrawnInTheSameFrame)
{
    // The first place holds a's group, which this frame draws before it needs a place for c's.
    ASSERT_EQ(groupsMadeBy({a, b}), 2u);
    EXPECT_EQ(groupsMadeBy({a, c}), 1u);
    EXPECT_EQ(groupsMadeBy({a, c}), 0u);
    // Neither is drawn again, so both places are taken.
    const TextureHandle d = makeTexture();
    EXPECT_EQ(groupsMadeBy({b, d}), 2u);
    // TearDown checks that no destroyed group was bound.
}

TEST_F(RendererKeptGroupTest, TheGroupReplacedIsDestroyedOnlyOnceTheNewOneIsMade)
{
    ASSERT_EQ(groupsMadeBy({a, b}), 2u);
    forwarding.destroyed.clear();
    forwarding.bindGroupsAllowed = forwarding.bindGroupsCreated;
    const auto result = renderer->render(listOf({c}));
    ASSERT_FALSE(result.has_value());
    EXPECT_EQ(result.error().message, "createBindGroup failed for the test");
    EXPECT_TRUE(forwarding.destroyed.empty());
    forwarding.bindGroupsAllowed = SIZE_MAX;
    EXPECT_EQ(groupsMadeBy({a, b}), 0u);

    EXPECT_EQ(groupsMadeBy({c}), 1u);
    EXPECT_EQ(forwarding.destroyed, std::vector<Destroyed>{Destroyed::BindGroup});
}

TEST_F(RendererKeptGroupTest, APairOfAFrameThatFailsCountsAsDrawnInIt)
{
    ASSERT_EQ(groupsMadeBy({a}), 1u);
    ASSERT_EQ(groupsMadeBy({b}), 1u);
    ASSERT_NO_FATAL_FAILURE(failFrameOf({a}));
    EXPECT_EQ(groupsMadeBy({c}), 1u); // in b's place
    EXPECT_EQ(groupsMadeBy({a}), 0u);
}

TEST_F(RendererKeptGroupTest, APairWhoseGroupIsMadeInAFrameThatFailsCountsAsDrawnInIt)
{
    ASSERT_EQ(groupsMadeBy({a}), 1u);
    ASSERT_EQ(groupsMadeBy({b}), 1u);
    ASSERT_NO_FATAL_FAILURE(failFrameOf({c})); // in a's place
    EXPECT_EQ(groupsMadeBy({a}), 1u);          // in b's
    EXPECT_EQ(groupsMadeBy({c}), 0u);
}

TEST_F(RendererKeptGroupTest, ANewPairTakesThePlaceADestroyedTexturesGroupLeftBeforeAnother)
{
    ASSERT_EQ(groupsMadeBy({a}), 1u);
    ASSERT_EQ(groupsMadeBy({b}), 1u);
    device.destroy(b);
    forwarding.destroyed.clear();
    EXPECT_EQ(groupsMadeBy({c}), 1u);
    EXPECT_EQ(forwarding.destroyed, std::vector<Destroyed>{Destroyed::BindGroup}); // b's
    EXPECT_EQ(groupsMadeBy({a}), 0u);
}

TEST_F(RendererTest, SpritesOfKeptPairsAllocateNothingHoweverManyBatchesTheyMake)
{
    UncountedDevice counted(device);
    RendererConfiguration configuration;
    configuration.budget = {.renderLists = 3, .sprites = 8, .draws = 8};
    auto created = Renderer::create(counted, configuration);
    ASSERT_TRUE(created.has_value());
    const TextureHandle t = makeTexture();
    const TextureHandle u = makeTexture();
    const SamplerHandle s = makeSampler();
    RenderList two;
    two.add(sprite("UI", t, s));
    two.add(sprite("UI", u, s));
    // Keeping the groups it makes allocates, which shows that what the renderer allocates is counted.
    EXPECT_GT(allocationsOf(counted, **created, two), 0u);

    RenderList alternating;
    for (size_t i = 0; i < 8; ++i)
    {
        alternating.add(sprite("UI", i % 2 == 0 ? t : u, s));
    }
    EXPECT_EQ(allocationsOf(counted, **created, alternating), 0u);
    EXPECT_EQ(commandsOf<DrawCommand>(device.frames().back()).size(), 8u);

    // Destroying the group of a destroyed texture allocates nothing either.
    finishFrames();
    const size_t groups = device.liveBindGroups();
    device.destroy(u);
    RenderList one;
    one.add(sprite("UI", t, s));
    EXPECT_EQ(allocationsOf(counted, **created, one), 0u);
    finishFrames();
    EXPECT_EQ(device.liveBindGroups(), groups - 1);
}

TEST_F(RendererTest, RenderReturnsTheErrorAndBindsNoKeptGroupWhenASpritesTextureHasBeenDestroyed)
{
    const TextureHandle t = makeTexture();
    RenderList list;
    list.add(sprite("UI", t, makeSampler()));
    ASSERT_TRUE(renderer->render(list).has_value());
    device.destroy(t);

    const auto result = renderer->render(list);
    ASSERT_FALSE(result.has_value());
    EXPECT_EQ(result.error().code, ngen::ErrorCode::InvalidArgument);
    EXPECT_TRUE(mentions(result.error(), "TextureHandle")) << result.error().message;
    ASSERT_EQ(device.frames().size(), 2u);
    EXPECT_TRUE(device.frames().back().empty());
}

TEST_F(RendererTest, RenderReturnsTheErrorOfADestroyedSamplerNotYetDrawnAndAKeptPairsIsRefusedWhenItIsBound)
{
    const TextureHandle t = makeTexture();
    const SamplerHandle undrawn = makeSampler();
    device.destroy(undrawn);
    RenderList list;
    list.add(sprite("UI", t, undrawn));
    const auto result = renderer->render(list);
    ASSERT_FALSE(result.has_value());
    EXPECT_EQ(result.error().code, ngen::ErrorCode::InvalidArgument);
    EXPECT_TRUE(mentions(result.error(), "SamplerHandle")) << result.error().message;

    const SamplerHandle kept = makeSampler();
    list.clear();
    list.add(sprite("UI", t, kept));
    ASSERT_TRUE(renderer->render(list).has_value());
    device.destroy(kept);
    ASSERT_TRUE(checked.problems.empty());
    EXPECT_EQ(renderer->render(list).value_or(FrameResult::Skipped), FrameResult::Presented);
    EXPECT_TRUE(groupsAt(device.frames().back(), BindingSlot::Material).empty());
    EXPECT_TRUE(commandsOf<DrawCommand>(device.frames().back()).empty());
    ASSERT_FALSE(checked.problems.empty());
    EXPECT_NE(checked.problems.front().find("bindGroup: the resource at binding 1 has been destroyed"),
              std::string::npos)
        << checked.problems.front();
    expectedProblems = 2; // the group, then the draw without it
}

TEST_F(RendererTest, DestroyingTheRendererFreesItsInstanceBuffersAndKeptSpriteGroups)
{
    finishFrames();
    const size_t buffers = device.liveBuffers();
    const size_t groups = device.liveBindGroups();
    {
        auto created = Renderer::create(device, RendererConfiguration{});
        ASSERT_TRUE(created.has_value());
        const SamplerHandle s = makeSampler();
        RenderList list;
        list.add(sprite("UI", makeTexture(), s));
        list.add(sprite("UI", makeTexture(), s));
        ASSERT_TRUE((*created)->render(list).has_value());
        EXPECT_GT(device.liveBuffers(), buffers);
        EXPECT_GT(device.liveBindGroups(), groups);
    }
    finishFrames();
    EXPECT_EQ(device.liveBuffers(), buffers);
    EXPECT_EQ(device.liveBindGroups(), groups);
}

TEST_F(RendererTest, CreateMakesAnInstanceBufferOfTheBudgetsSpritesForEachFrameInFlightAndNoneForABudgetOfNone)
{
    const auto vertexBuffers = [](const ForwardingDevice &forwarding) {
        std::vector<uint64_t> sizes;
        for (const BufferDescription &buffer : forwarding.bufferDescriptions)
        {
            if (buffer.usage == BufferUsage::Vertex)
            {
                sizes.push_back(buffer.size);
            }
        }
        return sizes;
    };
    EXPECT_EQ(RendererConfiguration{}.budget.sprites, 1024u);
    RendererConfiguration configuration;
    configuration.budget.sprites = 7;
    {
        ForwardingDevice forwarding(device);
        ASSERT_TRUE(Renderer::create(forwarding, configuration).has_value());
        EXPECT_EQ(vertexBuffers(forwarding), (std::vector<uint64_t>{7 * kInstanceBytes, 7 * kInstanceBytes}));
    }

    configuration.budget.sprites = 0;
    ForwardingDevice forwarding(device);
    auto created = Renderer::create(forwarding, configuration);
    ASSERT_TRUE(created.has_value());
    EXPECT_TRUE(vertexBuffers(forwarding).empty());
    RenderList list;
    list.add(item("UI", makePipeline(), makeBuffer(), 3));
    EXPECT_EQ((*created)->render(list).value_or(FrameResult::Skipped), FrameResult::Presented);
    EXPECT_EQ(commandsOf<DrawCommand>(onlyFrame()).size(), 1u);
}

TEST_F(RendererTest, RenderRewritesAnInstanceBufferOnlyOnceTheLastFrameThatDrewFromItHasFinished)
{
    ForwardingDevice forwarding(device);
    auto created = Renderer::create(forwarding, RendererConfiguration{});
    ASSERT_TRUE(created.has_value());
    const TextureHandle t = makeTexture();
    const SamplerHandle s = makeSampler();

    std::vector<BindVertexBufferCommand> drawn;
    for (size_t frame = 0; frame < 4; ++frame)
    {
        SCOPED_TRACE(frame);
        Sprite moved = sprite("UI", t, s);
        moved.position[0] = static_cast<float>(frame);
        RenderList list;
        list.add(moved);
        const size_t written = forwarding.bufferWrites.size();
        ASSERT_TRUE((*created)->render(list).has_value());
        drawn.push_back(instancesIn(device.frames().back()));

        EXPECT_EQ(drawnPositions(forwarding, drawn[frame], 1), std::vector<float>{static_cast<float>(frame)});
        if (frame > 0)
        {
            // The frame before is still in flight: what it reads is as it was.
            ASSERT_LT(device.framesFinished(), device.framesBegun() - 1);
            EXPECT_EQ(drawnPositions(forwarding, drawn[frame - 1], 1),
                      std::vector<float>{static_cast<float>(frame - 1)});
        }
        // The rotation, the light pool and the instances, written once the frame before last had finished.
        ASSERT_EQ(forwarding.bufferWrites.size(), written + 3);
        if (frame >= 2)
        {
            EXPECT_GE(forwarding.bufferWriteFramesFinished.back(), device.framesBegun() - 2);
        }
    }
    EXPECT_NE(drawn[0].buffer, drawn[1].buffer);
    EXPECT_EQ(drawn[2], drawn[0]);
    EXPECT_EQ(drawn[3], drawn[1]);
}

// The test's own frame takes the other buffer's turn, so the renderer goes by the device's count of frames.
TEST_F(RendererTest, RenderDrawsFromTheSameInstanceBufferAgainAfterAFrameBegunOnTheDeviceItself)
{
    RenderList list;
    list.add(sprite("UI", makeTexture(), makeSampler()));
    ASSERT_TRUE(renderer->render(list).has_value());
    checked.runFrame();
    ASSERT_TRUE(renderer->render(list).has_value());

    ASSERT_EQ(device.frames().size(), 3u);
    EXPECT_FALSE(instancesIn(device.frames()[0]).buffer.isNull());
    EXPECT_EQ(instancesIn(device.frames()[2]), instancesIn(device.frames()[0]));
}

TEST_F(RendererTest, RenderDrawsNoSpriteOfAnEarlierFrame)
{
    const TextureHandle t = makeTexture();
    const SamplerHandle s = makeSampler();
    RenderList list;
    list.add(sprite("Opaque", t, s));
    list.add(sprite("UI", t, s));
    ASSERT_TRUE(renderer->render(list).has_value());
    ASSERT_EQ(commandsOf<DrawCommand>(device.frames().back()).size(), 2u);

    list.clear();
    list.add(sprite("Transparent", t, s));
    ASSERT_TRUE(renderer->render(list).has_value());
    EXPECT_EQ(commandsOf<DrawCommand>(device.frames().back()), std::vector<DrawCommand>{(DrawCommand{4, 1, 0, 0})});
    EXPECT_EQ(commandsOf<BeginRenderingCommand>(device.frames().back()).size(), 1u);

    ASSERT_TRUE(renderer->render(RenderList{}).has_value());
    const std::vector<RecordedCommand> cleared{kInitial, BeginRenderingCommand{kClear}, EndRenderingCommand{}};
    EXPECT_EQ(device.frames().back(), cleared);
}

// More sprites than a sort that is only stable for short inputs keeps in order.
TEST_F(RendererTest, RenderDrawsAHundredSpritesOfTwoLayersLowestFirstAndEachLayerInListOrder)
{
    ForwardingDevice forwarding(device);
    auto created = Renderer::create(forwarding, RendererConfiguration{});
    ASSERT_TRUE(created.has_value());
    const TextureHandle t = makeTexture();
    const SamplerHandle s = makeSampler();

    RenderList list;
    std::vector<float> lower;
    std::vector<float> upper;
    for (int i = 0; i < 100; ++i)
    {
        const int32_t layer = i % 2 == 0 ? 1 : 0;
        Sprite placed = sprite("UI", t, s, layer);
        placed.position[0] = static_cast<float>(i);
        list.add(placed);
        (layer == 0 ? lower : upper).push_back(static_cast<float>(i));
    }
    ASSERT_TRUE((*created)->render(list).has_value());

    std::vector<float> expected = lower;
    expected.insert(expected.end(), upper.begin(), upper.end());
    EXPECT_EQ(drawnPositions(forwarding, instancesIn(onlyFrame()), 100), expected);
    EXPECT_EQ(commandsOf<DrawCommand>(onlyFrame()), std::vector<DrawCommand>{(DrawCommand{4, 100, 0, 0})});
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
    finishFrames();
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

    finishFrames();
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
    forwarding.forgetResourceCalls();

    RenderList list;
    list.add(ui);
    list.add(high);
    list.add(low);
    ASSERT_TRUE((*created)->render(list).has_value());

    // The frame's rotation and light pool are written first, then the instances, to buffers made before.
    EXPECT_TRUE(forwarding.bufferDescriptions.empty());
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

    EXPECT_EQ(device.liveBindGroups(), groups + 1); // the pair's group
    const std::vector<BindGroupHandle> bound = groupsAt(onlyFrame(), BindingSlot::Material);
    ASSERT_EQ(bound.size(), 2u);
    EXPECT_EQ(bound[0], bound[1]);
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
    finishFrames();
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
