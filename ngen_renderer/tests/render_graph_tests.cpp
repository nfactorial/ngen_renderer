// Spec: render-graph. Behaviour changes go through it.
#include <ngen/renderer/render_graph.h>
#include <ngen/rhi/fake_device.h>

#include "allocation_counter.h"
#include "checked_fake_device.h"
#include "error_mentions.h"

#include <gtest/gtest.h>

#include <array>
#include <limits>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <variant>
#include <vector>

using namespace ngen::renderer;
using namespace ngen::rhi;
using ngen::platform::NativeWindow;
using ngen::platform::Win32Handles;
using ngen::renderer::tests::CheckedFakeDevice;
using ngen::renderer::tests::mentions;

namespace
{
    constexpr std::array<float, 4> kBlack{0, 0, 0, 1};

    PassDescription pass(std::string name, const int32_t order, const ResourceId target,
                         const std::optional<std::array<float, 4>> clear = std::nullopt)
    {
        PassDescription description;
        description.name = std::move(name);
        description.order = order;
        description.color = {target, clear};
        return description;
    }

    void expectInvalidNaming(const RenderGraph &graph, const std::string &name, const std::string &reason = "")
    {
        const auto result = graph.compile();
        ASSERT_FALSE(result.has_value());
        EXPECT_EQ(result.error().code, ngen::ErrorCode::InvalidArgument);
        EXPECT_TRUE(mentions(result.error(), name)) << result.error().message;
        EXPECT_TRUE(mentions(result.error(), reason)) << result.error().message;
    }

    // What a draw needs: the pipeline and a buffer for its vertex binding 0. The passes bind them when executed on a
    // device, which refuses a draw without them.
    struct DrawSetup
    {
        PipelineHandle pipeline;
        BufferHandle vertices;
    };

    // The first acceptance's graph: "a" (order 2) and "b" (order 1, cleared) both write the swap chain image.
    RenderGraph firstGraph(std::vector<std::string> *const log = nullptr, const DrawSetup setup = {})
    {
        RenderGraph graph;
        const ResourceId image = graph.importTarget(SwapChainImage{}, ResourceState::Undefined);
        PassDescription a = pass("a", 2, image);
        PassDescription b = pass("b", 1, image, kBlack);
        a.record = [log, setup](CommandList &commands) {
            if (log)
            {
                log->push_back("a");
            }
            commands.bindPipeline(setup.pipeline);
            commands.bindVertexBuffer(0, setup.vertices);
            commands.draw(1);
        };
        b.record = [log, setup](CommandList &commands) {
            if (log)
            {
                log->push_back("b");
            }
            commands.bindPipeline(setup.pipeline);
            commands.bindVertexBuffer(0, setup.vertices);
            commands.draw(2);
        };
        graph.addPass(a);
        graph.addPass(b);
        return graph;
    }
} // namespace

TEST(RenderGraphTest, OrdersByOrderKeyWithBarriersAndLoadOps)
{
    const auto compiled = firstGraph().compile();
    ASSERT_TRUE(compiled.has_value());
    ASSERT_EQ(compiled->passes.size(), 2u);

    const CompiledPass &b = compiled->passes[0];
    EXPECT_EQ(b.name, "b");
    EXPECT_EQ(b.barriers,
              (std::vector<Barrier>{{SwapChainImage{}, ResourceState::Undefined, ResourceState::ColorAttachment}}));
    EXPECT_EQ(b.colorTarget, (ColorTarget{LoadOp::Clear, StoreOp::Store, kBlack}));

    const CompiledPass &a = compiled->passes[1];
    EXPECT_EQ(a.name, "a");
    EXPECT_EQ(a.barriers, (std::vector<Barrier>{
                              {SwapChainImage{}, ResourceState::ColorAttachment, ResourceState::ColorAttachment}}));
    EXPECT_EQ(a.colorTarget.load, LoadOp::Load);
    EXPECT_EQ(a.colorTarget.store, StoreOp::Store);
}

TEST(RenderGraphTest, EqualOrderRunsInOrderAdded)
{
    RenderGraph graph;
    const ResourceId image = graph.importTarget(SwapChainImage{}, ResourceState::Undefined);
    graph.addPass(pass("third", 5, image));
    graph.addPass(pass("first", 0, image));
    graph.addPass(pass("second", 0, image));
    graph.addPass(pass("fourth", 5, image));

    const auto compiled = graph.compile();
    ASSERT_TRUE(compiled.has_value());
    ASSERT_EQ(compiled->passes.size(), 4u);
    EXPECT_EQ(compiled->passes[0].name, "first");
    EXPECT_EQ(compiled->passes[1].name, "second");
    EXPECT_EQ(compiled->passes[2].name, "third");
    EXPECT_EQ(compiled->passes[3].name, "fourth");
}

TEST(RenderGraphTest, WritingUndefinedImportWithoutClearIsDontCare)
{
    RenderGraph graph;
    const ResourceId image = graph.importTarget(SwapChainImage{}, ResourceState::Undefined);
    graph.addPass(pass("p", 0, image));

    const auto compiled = graph.compile();
    ASSERT_TRUE(compiled.has_value());
    EXPECT_EQ(compiled->passes[0].colorTarget.load, LoadOp::DontCare);
    EXPECT_EQ(compiled->passes[0].colorTarget.store, StoreOp::Store);
}

TEST(RenderGraphTest, WritingColorAttachmentImportWithoutClearLoadsWithNoBarrier)
{
    RenderGraph graph;
    const ResourceId image = graph.importTarget(SwapChainImage{}, ResourceState::ColorAttachment);
    graph.addPass(pass("p", 0, image));

    const auto compiled = graph.compile();
    ASSERT_TRUE(compiled.has_value());
    EXPECT_EQ(compiled->passes[0].colorTarget.load, LoadOp::Load);
    EXPECT_TRUE(compiled->passes[0].barriers.empty());
}

TEST(RenderGraphTest, ClearWinsOverDefinedContents)
{
    RenderGraph graph;
    const ResourceId image = graph.importTarget(SwapChainImage{}, ResourceState::ColorAttachment);
    graph.addPass(pass("p", 0, image, std::array<float, 4>{0.25f, 0.5f, 0.75f, 1}));

    const auto compiled = graph.compile();
    ASSERT_TRUE(compiled.has_value());
    EXPECT_EQ(compiled->passes[0].colorTarget,
              (ColorTarget{LoadOp::Clear, StoreOp::Store, {0.25f, 0.5f, 0.75f, 1}}));
}

TEST(RenderGraphTest, ReadingAnUndefinedImportNoPassWritesIsInvalidArgumentNamingPass)
{
    RenderGraph graph;
    const ResourceId image = graph.importTarget(SwapChainImage{}, ResourceState::Undefined);
    const ResourceId other = graph.importTarget(TestImage{1}, ResourceState::Undefined);
    PassDescription reader = pass("reader", 0, image);
    reader.reads = {other};
    graph.addPass(reader);
    expectInvalidNaming(graph, "reader", "no defined contents");
}

TEST(RenderGraphTest, DuplicatePassNameIsInvalidArgumentNamingPass)
{
    RenderGraph graph;
    const ResourceId image = graph.importTarget(SwapChainImage{}, ResourceState::Undefined);
    graph.addPass(pass("same", 0, image));
    graph.addPass(pass("same", 1, image));
    expectInvalidNaming(graph, "same");
}

TEST(RenderGraphTest, EmptyPassNameIsInvalidArgument)
{
    RenderGraph graph;
    const ResourceId image = graph.importTarget(SwapChainImage{}, ResourceState::Undefined);
    graph.addPass(pass("", 0, image));
    const auto result = graph.compile();
    ASSERT_FALSE(result.has_value());
    EXPECT_EQ(result.error().code, ngen::ErrorCode::InvalidArgument);
}

TEST(RenderGraphTest, UnissuedResourceIsInvalidArgumentNamingPass)
{
    RenderGraph asTarget;
    asTarget.importTarget(SwapChainImage{}, ResourceState::Undefined);
    asTarget.addPass(pass("badTarget", 0, ResourceId{7}));
    expectInvalidNaming(asTarget, "badTarget");

    RenderGraph asRead;
    const ResourceId image = asRead.importTarget(SwapChainImage{}, ResourceState::Undefined);
    PassDescription reader = pass("badRead", 0, image);
    reader.reads = {ResourceId{7}};
    asRead.addPass(reader);
    expectInvalidNaming(asRead, "badRead");
}

TEST(RenderGraphTest, UnsetColorTargetIsInvalidArgumentNamingPass)
{
    RenderGraph graph;
    graph.importTarget(SwapChainImage{}, ResourceState::Undefined);
    PassDescription p;
    p.name = "unset";
    graph.addPass(p);
    expectInvalidNaming(graph, "unset", "color.target");
}

TEST(RenderGraphTest, SwapChainDepthAsColorTargetIsInvalidArgumentNamingPass)
{
    RenderGraph graph;
    const ResourceId depth = graph.importTarget(SwapChainDepth{}, ResourceState::Undefined);
    graph.addPass(pass("depthAsColor", 0, depth));
    expectInvalidNaming(graph, "depthAsColor", "color.target is the swap chain's depth image");
}

TEST(RenderGraphTest, ReadingOwnColorTargetIsInvalidArgumentNamingPass)
{
    RenderGraph graph;
    const ResourceId image = graph.importTarget(SwapChainImage{}, ResourceState::ColorAttachment);
    PassDescription p = pass("self", 0, image);
    p.reads = {image};
    graph.addPass(p);
    expectInvalidNaming(graph, "self", "own colour target");
}

TEST(RenderGraphTest, ReadingTheSwapChainImageIsInvalidArgumentNamingPass)
{
    RenderGraph graph;
    const ResourceId target = graph.importTarget(TestImage{1}, ResourceState::ColorAttachment);
    const ResourceId image = graph.importTarget(SwapChainImage{}, ResourceState::ColorAttachment);
    graph.addPass(pass("writer", 0, image));
    PassDescription reader = pass("sampler", 1, target);
    reader.reads = {image};
    graph.addPass(reader);
    expectInvalidNaming(graph, "sampler", "reads the swap chain image");
}

TEST(RenderGraphTest, ReadingTheSwapChainDepthImageIsInvalidArgumentNamingTheDepthImage)
{
    RenderGraph graph;
    const ResourceId target = graph.importTarget(SwapChainImage{}, ResourceState::ColorAttachment);
    const ResourceId depth = graph.importTarget(SwapChainDepth{}, ResourceState::DepthAttachment);
    PassDescription reader = pass("sampler", 0, target);
    reader.reads = {depth};
    graph.addPass(reader);
    expectInvalidNaming(graph, "sampler", "reads the swap chain's depth image");
}

TEST(RenderGraphTest, ReadingAnUndefinedImportAfterAPassWritesItFailsOnlyForTheSwapChain)
{
    RenderGraph graph;
    const ResourceId target = graph.importTarget(TestImage{1}, ResourceState::ColorAttachment);
    const ResourceId image = graph.importTarget(SwapChainImage{}, ResourceState::Undefined);
    graph.addPass(pass("writer", 0, image));
    PassDescription reader = pass("sampler", 1, target);
    reader.reads = {image};
    graph.addPass(reader);
    expectInvalidNaming(graph, "sampler", "swap chain");
}

TEST(RenderGraphTest, BarrierAddedWhenEarlierPassWroteEvenInSameState)
{
    RenderGraph graph;
    const ResourceId image = graph.importTarget(SwapChainImage{}, ResourceState::ColorAttachment);
    graph.addPass(pass("one", 0, image));
    graph.addPass(pass("two", 1, image));

    const auto compiled = graph.compile();
    ASSERT_TRUE(compiled.has_value());
    EXPECT_TRUE(compiled->passes[0].barriers.empty());
    EXPECT_EQ(compiled->passes[1].barriers,
              (std::vector<Barrier>{
                  {SwapChainImage{}, ResourceState::ColorAttachment, ResourceState::ColorAttachment}}));
}

TEST(RenderGraphTest, CompilingTwiceGivesEqualResults)
{
    const RenderGraph graph = firstGraph();
    const auto first = graph.compile();
    const auto second = graph.compile();
    ASSERT_TRUE(first.has_value());
    ASSERT_TRUE(second.has_value());
    ASSERT_EQ(first->passes.size(), second->passes.size());
    for (size_t i = 0; i < first->passes.size(); ++i)
    {
        EXPECT_EQ(first->passes[i].name, second->passes[i].name);
        EXPECT_EQ(first->passes[i].barriers, second->passes[i].barriers);
        EXPECT_EQ(first->passes[i].colorTarget, second->passes[i].colorTarget);
    }
}

TEST(RenderGraphTest, ClearRemovesPassesAndResources)
{
    RenderGraph graph = firstGraph();
    graph.clear();
    const auto empty = graph.compile();
    ASSERT_TRUE(empty.has_value());
    EXPECT_TRUE(empty->passes.empty());

    // The old ResourceId is no longer issued.
    graph.addPass(pass("p", 0, ResourceId{0}));
    expectInvalidNaming(graph, "p");

    graph.clear();
    const ResourceId image = graph.importTarget(SwapChainImage{}, ResourceState::Undefined);
    EXPECT_EQ(image, ResourceId{0});
}

TEST(RenderGraphTest, ExecuteRecordsBarriersRenderingAndCallbacksInOrder)
{
    FakeDevice device;
    ASSERT_TRUE(device.attachWindow(NativeWindow{Win32Handles{}}, {640, 480}).has_value());
    auto frame = device.beginFrame();
    ASSERT_TRUE(frame.has_value());

    const std::array<std::byte, 4> bytecode{};
    const auto shader = device.createShader(ShaderDescription{bytecode});
    ASSERT_TRUE(shader.has_value());
    GraphicsPipelineDescription pipelineDescription;
    pipelineDescription.vertex = {*shader, "main"};
    pipelineDescription.fragment = {*shader, "main"};
    pipelineDescription.bindings = {{0, 12}};
    const auto pipeline = device.createPipeline(pipelineDescription);
    ASSERT_TRUE(pipeline.has_value());
    const auto vertices = device.createBuffer(BufferDescription{64, BufferUsage::Vertex});
    ASSERT_TRUE(vertices.has_value());

    std::vector<std::string> log;
    RenderGraph graph = firstGraph(&log, DrawSetup{*pipeline, *vertices});
    ASSERT_TRUE(graph.execute(**frame).has_value());
    ASSERT_TRUE(device.endFrame().has_value());

    const std::vector<RecordedCommand> expected{
        Barrier{SwapChainImage{}, ResourceState::Undefined, ResourceState::ColorAttachment},
        BeginRenderingCommand{ColorTarget{LoadOp::Clear, StoreOp::Store, kBlack}},
        BindPipelineCommand{*pipeline},
        BindVertexBufferCommand{0, *vertices, 0},
        DrawCommand{2, 1, 0, 0},
        EndRenderingCommand{},
        Barrier{SwapChainImage{}, ResourceState::ColorAttachment, ResourceState::ColorAttachment},
        BeginRenderingCommand{ColorTarget{LoadOp::Load, StoreOp::Store, {0, 0, 0, 1}}},
        BindPipelineCommand{*pipeline},
        BindVertexBufferCommand{0, *vertices, 0},
        DrawCommand{1, 1, 0, 0},
        EndRenderingCommand{},
    };
    ASSERT_EQ(device.frames().size(), 1u);
    EXPECT_EQ(device.frames()[0], expected);
    EXPECT_EQ(log, (std::vector<std::string>{"b", "a"}));
}

TEST(RenderGraphTest, ImportingTheSwapChainImageTwiceIsInvalidArgumentNamingTheTarget)
{
    RenderGraph graph;
    const ResourceId first = graph.importTarget(SwapChainImage{}, ResourceState::Undefined);
    graph.importTarget(SwapChainImage{}, ResourceState::ColorAttachment);
    graph.addPass(pass("p", 0, first));
    expectInvalidNaming(graph, "SwapChainImage", "imported twice");
}

TEST(RenderGraphTest, ImportingTheSwapChainDepthTwiceIsInvalidArgumentNamingTheTarget)
{
    RenderGraph graph;
    graph.importTarget(SwapChainDepth{}, ResourceState::Undefined);
    graph.importTarget(SwapChainDepth{}, ResourceState::Undefined);
    expectInvalidNaming(graph, "SwapChainDepth", "imported twice");
}

TEST(RenderGraphTest, ImportingATestImageTwiceIsInvalidArgumentButDifferentIdsCompile)
{
    RenderGraph distinct;
    const ResourceId one = distinct.importTarget(TestImage{1}, ResourceState::Undefined);
    distinct.importTarget(TestImage{2}, ResourceState::Undefined);
    distinct.addPass(pass("p", 0, one));
    EXPECT_TRUE(distinct.compile().has_value());

    RenderGraph twice;
    const ResourceId first = twice.importTarget(TestImage{1}, ResourceState::Undefined);
    twice.importTarget(TestImage{1}, ResourceState::Undefined);
    twice.addPass(pass("p", 0, first));
    expectInvalidNaming(twice, "TestImage{1}", "imported twice");
}

TEST(RenderGraphTest, DuplicateImportIsReportedBeforeAnyPass)
{
    RenderGraph graph;
    graph.importTarget(TestImage{1}, ResourceState::Undefined);
    graph.importTarget(TestImage{1}, ResourceState::Undefined);
    graph.addPass(pass("", 0, ResourceId{9}));
    expectInvalidNaming(graph, "TestImage{1}", "imported twice");
}

TEST(RenderGraphTest, ExecuteRecordsNothingWhenAnImageIsImportedTwice)
{
    FakeDevice device;
    ASSERT_TRUE(device.attachWindow(NativeWindow{Win32Handles{}}, {640, 480}).has_value());
    auto frame = device.beginFrame();
    ASSERT_TRUE(frame.has_value());

    bool called = false;
    RenderGraph graph;
    const ResourceId first = graph.importTarget(SwapChainImage{}, ResourceState::Undefined);
    graph.importTarget(SwapChainImage{}, ResourceState::ColorAttachment);
    PassDescription p = pass("p", 0, first);
    p.record = [&called](CommandList &) { called = true; };
    graph.addPass(p);

    const auto result = graph.execute(**frame);
    ASSERT_FALSE(result.has_value());
    EXPECT_EQ(result.error().code, ngen::ErrorCode::InvalidArgument);
    EXPECT_TRUE(mentions(result.error(), "SwapChainImage")) << result.error().message;
    ASSERT_TRUE(device.endFrame().has_value());
    EXPECT_FALSE(called);
    EXPECT_TRUE(device.frames()[0].empty());
}

TEST(RenderGraphTest, ExecuteRecordsNothingWhenCompileFails)
{
    FakeDevice device;
    ASSERT_TRUE(device.attachWindow(NativeWindow{Win32Handles{}}, {640, 480}).has_value());
    auto frame = device.beginFrame();
    ASSERT_TRUE(frame.has_value());

    bool called = false;
    RenderGraph graph;
    const ResourceId image = graph.importTarget(SwapChainImage{}, ResourceState::Undefined);
    graph.addPass(pass("good", 0, image));
    PassDescription bad = pass("good", 1, image);
    bad.record = [&called](CommandList &) { called = true; };
    graph.addPass(bad);

    const auto result = graph.execute(**frame);
    ASSERT_FALSE(result.has_value());
    EXPECT_EQ(result.error().code, ngen::ErrorCode::InvalidArgument);
    ASSERT_TRUE(device.endFrame().has_value());
    EXPECT_FALSE(called);
    EXPECT_TRUE(device.frames()[0].empty());
}

namespace
{
    // "w" (order 1) writes the test image; "r" (order 2) writes the swap chain image and reads the test image.
    RenderGraph testImageGraph(const ResourceState testImageState = ResourceState::Undefined)
    {
        RenderGraph graph;
        const ResourceId swapChain = graph.importTarget(SwapChainImage{}, ResourceState::Undefined);
        const ResourceId test = graph.importTarget(TestImage{1}, testImageState);
        graph.addPass(pass("w", 1, test));
        PassDescription r = pass("r", 2, swapChain);
        r.reads = {test};
        graph.addPass(r);
        return graph;
    }
} // namespace

TEST(RenderGraphTest, ATestImageImportMayBeReadByAPassButTheSwapChainImageMayNot)
{
    const auto compiled = testImageGraph().compile();
    ASSERT_TRUE(compiled.has_value());
    ASSERT_EQ(compiled->passes.size(), 2u);
    EXPECT_EQ(compiled->passes[0].name, "w");
    EXPECT_EQ(compiled->passes[0].barriers,
              (std::vector<Barrier>{{TestImage{1}, ResourceState::Undefined, ResourceState::ColorAttachment}}));
    EXPECT_EQ(compiled->passes[1].name, "r");
    EXPECT_EQ(compiled->passes[1].barriers,
              (std::vector<Barrier>{{SwapChainImage{}, ResourceState::Undefined, ResourceState::ColorAttachment},
                                    {TestImage{1}, ResourceState::ColorAttachment, ResourceState::ShaderRead}}));
}

TEST(RenderGraphTest, ReadingATestImageAlreadyShaderReadNeedsNoBarrier)
{
    RenderGraph graph;
    const ResourceId swapChain = graph.importTarget(SwapChainImage{}, ResourceState::Undefined);
    const ResourceId test = graph.importTarget(TestImage{1}, ResourceState::ShaderRead);
    for (const char *const name : {"first", "second"})
    {
        PassDescription p = pass(name, 0, swapChain);
        p.reads = {test};
        graph.addPass(p);
    }

    const auto compiled = graph.compile();
    ASSERT_TRUE(compiled.has_value());
    ASSERT_EQ(compiled->passes.size(), 2u);
    for (const CompiledPass &compiledPass : compiled->passes)
    {
        for (const Barrier &barrier : compiledPass.barriers)
        {
            EXPECT_NE(barrier.target, BarrierTarget{TestImage{1}}) << compiledPass.name;
        }
    }
}

TEST(RenderGraphTest, ReadingATestImageItWritesIsInvalidArgumentNamingPass)
{
    RenderGraph graph;
    const ResourceId test = graph.importTarget(TestImage{1}, ResourceState::ShaderRead);
    PassDescription p = pass("self", 0, test);
    p.reads = {test};
    graph.addPass(p);
    expectInvalidNaming(graph, "self");
}

TEST(RenderGraphTest, ReadingTheSwapChainImageImportedAsColorAttachmentIsInvalidArgumentNamingPass)
{
    RenderGraph graph;
    const ResourceId test = graph.importTarget(TestImage{1}, ResourceState::ColorAttachment);
    const ResourceId image = graph.importTarget(SwapChainImage{}, ResourceState::ColorAttachment);
    PassDescription p = pass("sampler", 0, test);
    p.reads = {image};
    graph.addPass(p);
    expectInvalidNaming(graph, "sampler", "swap chain");
}

TEST(RenderGraphTest, ExecuteOfAGraphUsingATestImageIsInvalidArgumentNamingTheFirstPassAndRecordsNothing)
{
    FakeDevice device;
    ASSERT_TRUE(device.attachWindow(NativeWindow{Win32Handles{}}, {640, 480}).has_value());
    auto frame = device.beginFrame();
    ASSERT_TRUE(frame.has_value());

    const auto result = testImageGraph().execute(**frame);
    ASSERT_FALSE(result.has_value());
    EXPECT_EQ(result.error().code, ngen::ErrorCode::InvalidArgument);
    EXPECT_TRUE(mentions(result.error(), "\"w\"")) << result.error().message;
    ASSERT_TRUE(device.endFrame().has_value());
    EXPECT_TRUE(device.frames()[0].empty());
}

TEST(RenderGraphTest, ExecuteNamesAPassThatOnlyReadsATestImage)
{
    FakeDevice device;
    ASSERT_TRUE(device.attachWindow(NativeWindow{Win32Handles{}}, {640, 480}).has_value());
    auto frame = device.beginFrame();
    ASSERT_TRUE(frame.has_value());

    RenderGraph graph;
    const ResourceId swapChain = graph.importTarget(SwapChainImage{}, ResourceState::Undefined);
    const ResourceId test = graph.importTarget(TestImage{1}, ResourceState::ShaderRead);
    graph.addPass(pass("ok", 0, swapChain));
    PassDescription reader = pass("reader", 1, swapChain);
    reader.reads = {test};
    graph.addPass(reader);

    const auto result = graph.execute(**frame);
    ASSERT_FALSE(result.has_value());
    EXPECT_EQ(result.error().code, ngen::ErrorCode::InvalidArgument);
    EXPECT_TRUE(mentions(result.error(), "\"reader\"")) << result.error().message;
    EXPECT_FALSE(mentions(result.error(), "\"ok\""));
    ASSERT_TRUE(device.endFrame().has_value());
    EXPECT_TRUE(device.frames()[0].empty());
}

namespace
{
    PassDescription depthPass(std::string name, const int32_t order, const ResourceId color, const ResourceId depth,
                              const float clearDepth)
    {
        PassDescription description = pass(std::move(name), order, color);
        description.depth = DepthWrite{depth, clearDepth};
        return description;
    }

    // The swap chain image and its depth image, both Undefined, and the two-pass depth graph of the acceptance:
    // "a" (order 1, clearDepth 0) then "b" (order 2, clearDepth 0.5).
    RenderGraph twoDepthPassGraph()
    {
        RenderGraph graph;
        const ResourceId image = graph.importTarget(SwapChainImage{}, ResourceState::Undefined);
        const ResourceId depth = graph.importTarget(SwapChainDepth{}, ResourceState::Undefined);
        graph.addPass(depthPass("a", 1, image, depth, 0));
        graph.addPass(depthPass("b", 2, image, depth, 0.5f));
        return graph;
    }
} // namespace

TEST(RenderGraphDepthTest, SinglePassClearsDepthWithBarriersAndDontCareStore)
{
    RenderGraph graph;
    const ResourceId image = graph.importTarget(SwapChainImage{}, ResourceState::Undefined);
    const ResourceId depth = graph.importTarget(SwapChainDepth{}, ResourceState::Undefined);
    graph.addPass(depthPass("a", 1, image, depth, 0));

    const auto compiled = graph.compile();
    ASSERT_TRUE(compiled.has_value());
    EXPECT_EQ(compiled->passes[0].barriers,
              (std::vector<Barrier>{{SwapChainImage{}, ResourceState::Undefined, ResourceState::ColorAttachment},
                                    {SwapChainDepth{}, ResourceState::Undefined, ResourceState::DepthAttachment}}));
    EXPECT_EQ(compiled->passes[0].depthTarget, (DepthTarget{LoadOp::Clear, StoreOp::DontCare, 0}));
}

TEST(RenderGraphDepthTest, SecondPassLoadsAndFirstPassStores)
{
    const auto compiled = twoDepthPassGraph().compile();
    ASSERT_TRUE(compiled.has_value());
    EXPECT_EQ(compiled->passes[0].depthTarget, (DepthTarget{LoadOp::Clear, StoreOp::Store, 0}));
    EXPECT_EQ(compiled->passes[1].barriers,
              (std::vector<Barrier>{
                  {SwapChainImage{}, ResourceState::ColorAttachment, ResourceState::ColorAttachment},
                  {SwapChainDepth{}, ResourceState::DepthAttachment, ResourceState::DepthAttachment}}));
    EXPECT_EQ(compiled->passes[1].depthTarget, (DepthTarget{LoadOp::Load, StoreOp::DontCare, 0.5f}));
}

TEST(RenderGraphDepthTest, ImportedDepthAttachmentStillClearsWithNoBarrier)
{
    RenderGraph graph;
    const ResourceId image = graph.importTarget(SwapChainImage{}, ResourceState::Undefined);
    const ResourceId depth = graph.importTarget(SwapChainDepth{}, ResourceState::DepthAttachment);
    graph.addPass(depthPass("a", 1, image, depth, 1));

    const auto compiled = graph.compile();
    ASSERT_TRUE(compiled.has_value());
    EXPECT_EQ(compiled->passes[0].barriers,
              (std::vector<Barrier>{{SwapChainImage{}, ResourceState::Undefined, ResourceState::ColorAttachment}}));
    EXPECT_EQ(compiled->passes[0].depthTarget, (DepthTarget{LoadOp::Clear, StoreOp::DontCare, 1}));
}

TEST(RenderGraphDepthTest, PassWithoutDepthLeavesDepthTrackingAlone)
{
    RenderGraph graph;
    const ResourceId image = graph.importTarget(SwapChainImage{}, ResourceState::Undefined);
    const ResourceId depth = graph.importTarget(SwapChainDepth{}, ResourceState::Undefined);
    graph.addPass(depthPass("first", 1, image, depth, 0));
    graph.addPass(pass("second", 2, image));

    auto compiled = graph.compile();
    ASSERT_TRUE(compiled.has_value());
    EXPECT_FALSE(compiled->passes[1].depthTarget.has_value());
    for (const Barrier &barrier : compiled->passes[1].barriers)
    {
        EXPECT_FALSE(std::holds_alternative<SwapChainDepth>(barrier.target));
    }
    EXPECT_EQ(compiled->passes[0].depthTarget, (DepthTarget{LoadOp::Clear, StoreOp::DontCare, 0}));

    graph.addPass(depthPass("third", 3, image, depth, 0.25f));
    compiled = graph.compile();
    ASSERT_TRUE(compiled.has_value());
    EXPECT_EQ(compiled->passes[2].depthTarget, (DepthTarget{LoadOp::Load, StoreOp::DontCare, 0.25f}));
    EXPECT_EQ(compiled->passes[2].barriers.back(),
              (Barrier{SwapChainDepth{}, ResourceState::DepthAttachment, ResourceState::DepthAttachment}));
    EXPECT_EQ(compiled->passes[0].depthTarget, (DepthTarget{LoadOp::Clear, StoreOp::Store, 0}));
}

TEST(RenderGraphDepthTest, PassWithoutDepthHasNoDepthTarget)
{
    const auto compiled = firstGraph().compile();
    ASSERT_TRUE(compiled.has_value());
    EXPECT_FALSE(compiled->passes[0].depthTarget.has_value());
    EXPECT_FALSE(compiled->passes[1].depthTarget.has_value());
}

TEST(RenderGraphDepthTest, UnissuedDepthTargetIsInvalidArgumentNamingPass)
{
    RenderGraph graph;
    const ResourceId image = graph.importTarget(SwapChainImage{}, ResourceState::Undefined);
    graph.addPass(depthPass("p", 0, image, ResourceId{9}, 0));
    expectInvalidNaming(graph, "p", "depth.target");

    RenderGraph unset;
    const ResourceId unsetImage = unset.importTarget(SwapChainImage{}, ResourceState::Undefined);
    PassDescription unsetPass = pass("unset", 0, unsetImage);
    unsetPass.depth = DepthWrite{};
    unset.addPass(unsetPass);
    expectInvalidNaming(unset, "unset", "depth.target");
}

TEST(RenderGraphDepthTest, SwapChainImageAsDepthTargetIsInvalidArgumentNamingPass)
{
    RenderGraph graph;
    const ResourceId image = graph.importTarget(SwapChainImage{}, ResourceState::Undefined);
    const ResourceId test = graph.importTarget(TestImage{1}, ResourceState::Undefined);
    graph.addPass(depthPass("p", 0, test, image, 0));
    expectInvalidNaming(graph, "p", "depth.target is the swap chain image");
}

TEST(RenderGraphDepthTest, OneImageAsColorAndDepthTargetIsInvalidArgumentNamingPass)
{
    RenderGraph graph;
    const ResourceId test = graph.importTarget(TestImage{1}, ResourceState::Undefined);
    graph.addPass(depthPass("p", 0, test, test, 0));
    expectInvalidNaming(graph, "p", "colour target");
}

TEST(RenderGraphDepthTest, ClearDepthOutsideZeroToOneOrNotFiniteIsInvalidArgumentNamingPass)
{
    for (const float bad : {1.5f, -0.5f, std::numeric_limits<float>::quiet_NaN(),
                            std::numeric_limits<float>::infinity()})
    {
        RenderGraph graph;
        const ResourceId image = graph.importTarget(SwapChainImage{}, ResourceState::Undefined);
        const ResourceId depth = graph.importTarget(SwapChainDepth{}, ResourceState::Undefined);
        graph.addPass(depthPass("p", 0, image, depth, bad));
        expectInvalidNaming(graph, "p", "clearDepth");
    }
}

TEST(RenderGraphDepthTest, ReadingOwnDepthTargetIsInvalidArgumentNamingPass)
{
    RenderGraph graph;
    const ResourceId image = graph.importTarget(SwapChainImage{}, ResourceState::Undefined);
    const ResourceId test = graph.importTarget(TestImage{1}, ResourceState::ShaderRead);
    PassDescription p = depthPass("p", 0, image, test, 0);
    p.reads = {test};
    graph.addPass(p);
    expectInvalidNaming(graph, "p", "own depth target");
}

TEST(RenderGraphDepthTest, DepthChecksRunBeforeReadChecks)
{
    RenderGraph graph;
    const ResourceId image = graph.importTarget(SwapChainImage{}, ResourceState::Undefined);
    PassDescription p = depthPass("p", 0, image, image, 0);
    p.reads = {ResourceId{9}};
    graph.addPass(p);
    expectInvalidNaming(graph, "p", "depth.target");
}

TEST(RenderGraphDepthTest, ATestImageMayBeDepthAndDepthBarrierPrecedesReads)
{
    RenderGraph graph;
    const ResourceId image = graph.importTarget(SwapChainImage{}, ResourceState::Undefined);
    const ResourceId depth = graph.importTarget(TestImage{1}, ResourceState::Undefined);
    const ResourceId sampled = graph.importTarget(TestImage{2}, ResourceState::Undefined);
    graph.addPass(pass("w", 0, sampled));
    PassDescription p = depthPass("p", 1, image, depth, 0);
    p.reads = {sampled};
    graph.addPass(p);

    const auto compiled = graph.compile();
    ASSERT_TRUE(compiled.has_value());
    EXPECT_EQ(compiled->passes[1].barriers,
              (std::vector<Barrier>{{SwapChainImage{}, ResourceState::Undefined, ResourceState::ColorAttachment},
                                    {TestImage{1}, ResourceState::Undefined, ResourceState::DepthAttachment},
                                    {TestImage{2}, ResourceState::ColorAttachment, ResourceState::ShaderRead}}));
}

TEST(RenderGraphDepthTest, ExecuteRecordsDepthTargetsOnBeginRendering)
{
    std::vector<std::pair<Severity, std::string>> messages;
    DeviceDescription description;
    description.messageSink = [&messages](const Severity severity, const std::string_view text) {
        messages.emplace_back(severity, std::string(text));
    };
    FakeDevice device(std::move(description));
    ASSERT_TRUE(device.attachWindow(NativeWindow{Win32Handles{}}, {640, 480}).has_value());
    auto frame = device.beginFrame();
    ASSERT_TRUE(frame.has_value());

    ASSERT_TRUE(twoDepthPassGraph().execute(**frame).has_value());
    ASSERT_TRUE(device.endFrame().has_value());

    const ColorTarget first{LoadOp::DontCare, StoreOp::Store, {0, 0, 0, 1}};
    const ColorTarget second{LoadOp::Load, StoreOp::Store, {0, 0, 0, 1}};
    const std::vector<RecordedCommand> expected{
        Barrier{SwapChainImage{}, ResourceState::Undefined, ResourceState::ColorAttachment},
        Barrier{SwapChainDepth{}, ResourceState::Undefined, ResourceState::DepthAttachment},
        BeginRenderingCommand{first, DepthTarget{LoadOp::Clear, StoreOp::Store, 0}},
        EndRenderingCommand{},
        Barrier{SwapChainImage{}, ResourceState::ColorAttachment, ResourceState::ColorAttachment},
        Barrier{SwapChainDepth{}, ResourceState::DepthAttachment, ResourceState::DepthAttachment},
        BeginRenderingCommand{second, DepthTarget{LoadOp::Load, StoreOp::DontCare, 0.5f}},
        EndRenderingCommand{},
    };
    ASSERT_EQ(device.frames().size(), 1u);
    EXPECT_EQ(device.frames()[0], expected);
    for (const auto &[severity, text] : messages)
    {
        EXPECT_LT(severity, Severity::Warning) << text;
    }
}

TEST(RenderGraphDepthTest, ExecuteWithATestImageAsDepthIsInvalidArgumentNamingPassAndRecordsNothing)
{
    FakeDevice device;
    ASSERT_TRUE(device.attachWindow(NativeWindow{Win32Handles{}}, {640, 480}).has_value());
    auto frame = device.beginFrame();
    ASSERT_TRUE(frame.has_value());

    RenderGraph graph;
    const ResourceId image = graph.importTarget(SwapChainImage{}, ResourceState::Undefined);
    const ResourceId test = graph.importTarget(TestImage{1}, ResourceState::Undefined);
    graph.addPass(depthPass("d", 0, image, test, 0));

    const auto result = graph.execute(**frame);
    ASSERT_FALSE(result.has_value());
    EXPECT_EQ(result.error().code, ngen::ErrorCode::InvalidArgument);
    EXPECT_TRUE(mentions(result.error(), "\"d\"")) << result.error().message;
    ASSERT_TRUE(device.endFrame().has_value());
    EXPECT_TRUE(device.frames()[0].empty());
}

TEST(RenderGraphDepthTest, SwapChainImageAsColorAndDepthReportsTheDepthSwapChainCheckFirst)
{
    RenderGraph graph;
    const ResourceId image = graph.importTarget(SwapChainImage{}, ResourceState::Undefined);
    graph.addPass(depthPass("p", 0, image, image, 0));
    expectInvalidNaming(graph, "p", "swap chain image");
}

TEST(RenderGraphDepthTest, OwnColorTargetIsCheckedBeforeClearDepth)
{
    RenderGraph graph;
    const ResourceId test = graph.importTarget(TestImage{1}, ResourceState::Undefined);
    graph.addPass(depthPass("p", 0, test, test, 2));
    expectInvalidNaming(graph, "p", "own colour target");
}

TEST(RenderGraphDepthTest, ColorChecksRunBeforeDepthChecks)
{
    RenderGraph graph;
    const ResourceId image = graph.importTarget(SwapChainImage{}, ResourceState::Undefined);
    const ResourceId depth = graph.importTarget(SwapChainDepth{}, ResourceState::Undefined);
    graph.addPass(depthPass("p", 0, depth, image, 0));
    expectInvalidNaming(graph, "p", "color.target");
}

TEST(RenderGraphDepthTest, ReadingOwnDepthTargetIsCheckedBeforeDefinedContents)
{
    RenderGraph graph;
    const ResourceId image = graph.importTarget(SwapChainImage{}, ResourceState::Undefined);
    const ResourceId test = graph.importTarget(TestImage{1}, ResourceState::Undefined);
    PassDescription p = depthPass("p", 0, image, test, 0);
    p.reads = {test};
    graph.addPass(p);
    expectInvalidNaming(graph, "p", "own depth target");
}

TEST(RenderGraphDepthTest, ReadingTheSwapChainDepthImageIsInvalidArgumentNamingPass)
{
    RenderGraph graph;
    const ResourceId image = graph.importTarget(SwapChainImage{}, ResourceState::Undefined);
    const ResourceId depth = graph.importTarget(SwapChainDepth{}, ResourceState::Undefined);
    graph.addPass(depthPass("writer", 1, image, depth, 0));
    PassDescription reader = pass("reader", 2, image);
    reader.reads = {depth};
    graph.addPass(reader);
    expectInvalidNaming(graph, "reader", "depth image");
}

TEST(RenderGraphDepthTest, DepthImageReadByALaterPassIsStored)
{
    RenderGraph graph;
    const ResourceId image = graph.importTarget(SwapChainImage{}, ResourceState::Undefined);
    const ResourceId test = graph.importTarget(TestImage{1}, ResourceState::Undefined);
    graph.addPass(depthPass("w", 1, image, test, 0));
    PassDescription reader = pass("r", 2, image);
    reader.reads = {test};
    graph.addPass(reader);

    const auto compiled = graph.compile();
    ASSERT_TRUE(compiled.has_value());
    EXPECT_EQ(compiled->passes[0].depthTarget, (DepthTarget{LoadOp::Clear, StoreOp::Store, 0}));
    EXPECT_EQ(compiled->passes[1].barriers.back(),
              (Barrier{TestImage{1}, ResourceState::DepthAttachment, ResourceState::ShaderRead}));
}

TEST(RenderGraphDepthTest, DepthImageLoadedAsColorByALaterPassIsStored)
{
    RenderGraph graph;
    const ResourceId image = graph.importTarget(SwapChainImage{}, ResourceState::Undefined);
    const ResourceId test = graph.importTarget(TestImage{1}, ResourceState::Undefined);
    graph.addPass(depthPass("w", 1, image, test, 0));
    graph.addPass(pass("c", 2, test));

    const auto compiled = graph.compile();
    ASSERT_TRUE(compiled.has_value());
    EXPECT_EQ(compiled->passes[0].depthTarget, (DepthTarget{LoadOp::Clear, StoreOp::Store, 0}));
    EXPECT_EQ(compiled->passes[1].colorTarget.load, LoadOp::Load);
}

TEST(RenderGraphDepthTest, DepthImageClearedAsColorByALaterPassIsNotStored)
{
    RenderGraph graph;
    const ResourceId image = graph.importTarget(SwapChainImage{}, ResourceState::Undefined);
    const ResourceId test = graph.importTarget(TestImage{1}, ResourceState::Undefined);
    graph.addPass(depthPass("w", 1, image, test, 0));
    graph.addPass(pass("c", 2, test, kBlack));

    const auto compiled = graph.compile();
    ASSERT_TRUE(compiled.has_value());
    EXPECT_EQ(compiled->passes[0].depthTarget, (DepthTarget{LoadOp::Clear, StoreOp::DontCare, 0}));
}

namespace
{
    // A 64 x 32 R16G16B16A16Float render target and a Depth one of its size.
    struct TextureTargets
    {
        TextureHandle color;
        TextureHandle depth;
    };

    TextureTargets createTextureTargets(FakeDevice &device)
    {
        TextureDescription description{64, 32, TextureFormat::R16G16B16A16Float};
        description.renderTarget = true;
        const auto color = device.createTexture(description);
        description.format = TextureFormat::Depth;
        const auto depth = device.createTexture(description);
        EXPECT_TRUE(color.has_value());
        EXPECT_TRUE(depth.has_value());
        return {color.value_or(TextureHandle{}), depth.value_or(TextureHandle{})};
    }

    // "view" (order 1) writes t with a clear and depth {d, 0}; "main" (order 2) writes the swap chain image and reads t.
    RenderGraph textureGraph(const TextureTargets &targets)
    {
        RenderGraph graph;
        const ResourceId t = graph.importTarget(targets.color, ResourceState::ShaderRead);
        const ResourceId d = graph.importTarget(targets.depth, ResourceState::ShaderRead);
        const ResourceId swapChain = graph.importTarget(SwapChainImage{}, ResourceState::Undefined);
        PassDescription view = pass("view", 1, t, kBlack);
        view.depth = DepthWrite{d, 0};
        graph.addPass(view);
        PassDescription main = pass("main", 2, swapChain);
        main.reads = {t};
        graph.addPass(main);
        return graph;
    }
} // namespace

TEST(RenderGraphTextureTest, DrawingToTexturesThenReadingOneHasItsBarriersAndTargets)
{
    CheckedFakeDevice checked;
    const TextureTargets targets = createTextureTargets(checked.device);
    const TextureHandle t = targets.color;
    const TextureHandle d = targets.depth;
    RenderGraph graph = textureGraph(targets);

    const auto compiled = graph.compile();
    ASSERT_TRUE(compiled.has_value());
    ASSERT_EQ(compiled->passes.size(), 2u);

    const std::vector<Barrier> viewBarriers{{t, ResourceState::ShaderRead, ResourceState::ColorAttachment},
                                            {d, ResourceState::ShaderRead, ResourceState::DepthAttachment}};
    const ColorTarget viewColor{LoadOp::Clear, StoreOp::Store, kBlack, t};
    const DepthTarget viewDepth{LoadOp::Clear, StoreOp::DontCare, 0, d};
    EXPECT_EQ(compiled->passes[0].name, "view");
    EXPECT_EQ(compiled->passes[0].barriers, viewBarriers);
    EXPECT_EQ(compiled->passes[0].colorTarget, viewColor);
    EXPECT_EQ(compiled->passes[0].depthTarget, viewDepth);

    const std::vector<Barrier> mainBarriers{
        {SwapChainImage{}, ResourceState::Undefined, ResourceState::ColorAttachment},
        {t, ResourceState::ColorAttachment, ResourceState::ShaderRead}};
    EXPECT_EQ(compiled->passes[1].name, "main");
    EXPECT_EQ(compiled->passes[1].barriers, mainBarriers);
    const ColorTarget mainColor{LoadOp::DontCare, StoreOp::Store};
    EXPECT_EQ(compiled->passes[1].colorTarget, mainColor);
    EXPECT_FALSE(compiled->passes[1].depthTarget.has_value());

    const auto frame = checked.device.beginFrame();
    ASSERT_TRUE(frame.has_value());
    ASSERT_TRUE(graph.execute(**frame).has_value());
    ASSERT_TRUE(checked.device.endFrame().has_value());

    const std::vector<RecordedCommand> expected{
        viewBarriers[0],
        viewBarriers[1],
        BeginRenderingCommand{viewColor, viewDepth},
        EndRenderingCommand{},
        mainBarriers[0],
        mainBarriers[1],
        BeginRenderingCommand{mainColor},
        EndRenderingCommand{},
    };
    ASSERT_EQ(checked.device.frames().size(), 1u);
    EXPECT_EQ(checked.device.frames()[0], expected);
    EXPECT_TRUE(checked.problems.empty()) << checked.problems.front();
}

TEST(RenderGraphTextureTest, ImportingATextureTwiceIsInvalidArgumentNamingItsSpelling)
{
    CheckedFakeDevice checked;
    const TextureHandle t = createTextureTargets(checked.device).color;

    RenderGraph graph;
    graph.importTarget(t, ResourceState::ShaderRead);
    graph.importTarget(t, ResourceState::ShaderRead);
    expectInvalidNaming(graph, "Texture{" + std::to_string(t.index) + ", " + std::to_string(t.generation) + "}",
                        "imported twice");
    EXPECT_TRUE(checked.problems.empty()) << checked.problems.front();
}

TEST(RenderGraphTextureTest, ASecondDepthPassThatClearsLeavesTheFirstNotStoring)
{
    CheckedFakeDevice checked;
    const TextureHandle d = createTextureTargets(checked.device).depth;

    for (const bool clear : {true, false})
    {
        RenderGraph graph;
        const ResourceId swapChain = graph.importTarget(SwapChainImage{}, ResourceState::Undefined);
        const ResourceId depth = graph.importTarget(d, ResourceState::ShaderRead);
        graph.addPass(depthPass("a", 1, swapChain, depth, 0));
        PassDescription second = depthPass("b", 2, swapChain, depth, 0);
        second.depth->clear = clear;
        graph.addPass(second);

        const auto compiled = graph.compile();
        ASSERT_TRUE(compiled.has_value());
        EXPECT_EQ(compiled->passes[0].depthTarget,
                  (DepthTarget{LoadOp::Clear, clear ? StoreOp::DontCare : StoreOp::Store, 0, d}));
        EXPECT_EQ(compiled->passes[1].depthTarget,
                  (DepthTarget{clear ? LoadOp::Clear : LoadOp::Load, StoreOp::DontCare, 0, d}));
        EXPECT_EQ(compiled->passes[1].barriers.back(),
                  (Barrier{d, ResourceState::DepthAttachment, ResourceState::DepthAttachment}));
    }
    EXPECT_TRUE(checked.problems.empty()) << checked.problems.front();
}

TEST(RenderGraphDepthTest, DepthStoreFollowsOnlyTheNextPassThatUsesTheImage)
{
    // The next user clears the image as depth, and only a pass after that reads it: the reader needs the second
    // pass's depth, not the first's.
    RenderGraph clearedThenRead;
    const ResourceId image = clearedThenRead.importTarget(SwapChainImage{}, ResourceState::Undefined);
    const ResourceId test = clearedThenRead.importTarget(TestImage{1}, ResourceState::Undefined);
    clearedThenRead.addPass(depthPass("a", 1, image, test, 0));
    PassDescription b = depthPass("b", 2, image, test, 0);
    b.depth->clear = true;
    clearedThenRead.addPass(b);
    PassDescription reader = pass("reader", 3, image);
    reader.reads = {test};
    clearedThenRead.addPass(reader);

    auto compiled = clearedThenRead.compile();
    ASSERT_TRUE(compiled.has_value());
    EXPECT_EQ(compiled->passes[0].depthTarget, (DepthTarget{LoadOp::Clear, StoreOp::DontCare, 0}));
    EXPECT_EQ(compiled->passes[1].depthTarget, (DepthTarget{LoadOp::Clear, StoreOp::Store, 0}));

    // The next user clears the image as a colour target, and a later pass loads it as depth.
    RenderGraph overwrittenThenLoaded;
    const ResourceId swapChain = overwrittenThenLoaded.importTarget(SwapChainImage{}, ResourceState::Undefined);
    const ResourceId shared = overwrittenThenLoaded.importTarget(TestImage{1}, ResourceState::Undefined);
    overwrittenThenLoaded.addPass(depthPass("a", 1, swapChain, shared, 0));
    overwrittenThenLoaded.addPass(pass("overwrite", 2, shared, kBlack));
    overwrittenThenLoaded.addPass(depthPass("c", 3, swapChain, shared, 0));

    compiled = overwrittenThenLoaded.compile();
    ASSERT_TRUE(compiled.has_value());
    EXPECT_EQ(compiled->passes[0].depthTarget, (DepthTarget{LoadOp::Clear, StoreOp::DontCare, 0}));
    EXPECT_EQ(compiled->passes[2].depthTarget, (DepthTarget{LoadOp::Load, StoreOp::DontCare, 0}));
}

namespace
{
    constexpr std::string_view kNullTextureMessage = "compile: a null texture is imported";

    void expectCompileMessage(const RenderGraph &graph, const std::string_view message)
    {
        const auto result = graph.compile();
        ASSERT_FALSE(result.has_value());
        EXPECT_EQ(result.error().code, ngen::ErrorCode::InvalidArgument);
        EXPECT_EQ(result.error().message, message);
    }
} // namespace

TEST(RenderGraphTextureTest, ImportingANullTextureIsInvalidArgumentHoweverItIsUsedAndRecordsNothing)
{
    enum class Use
    {
        Color,
        Depth,
        Read,
        None
    };

    // A handle is null by its isNull(), whatever its index.
    for (const TextureHandle null : {TextureHandle{}, TextureHandle{3, 0}})
    {
        ASSERT_TRUE(null.isNull());
        for (const Use use : {Use::Color, Use::Depth, Use::Read, Use::None})
        {
            SCOPED_TRACE(static_cast<int>(use));
            RenderGraph graph;
            const ResourceId texture = graph.importTarget(null, ResourceState::ShaderRead);
            const ResourceId swapChain = graph.importTarget(SwapChainImage{}, ResourceState::Undefined);
            PassDescription p = pass("p", 0, use == Use::Color ? texture : swapChain);
            if (use == Use::Depth)
            {
                p.depth = DepthWrite{texture, 0};
            }
            if (use == Use::Read)
            {
                p.reads = {texture};
            }
            graph.addPass(p);
            expectCompileMessage(graph, kNullTextureMessage);

            CheckedFakeDevice checked;
            const auto frame = checked.device.beginFrame();
            ASSERT_TRUE(frame.has_value());
            const auto result = graph.execute(**frame);
            ASSERT_FALSE(result.has_value());
            EXPECT_EQ(result.error().message, kNullTextureMessage);
            ASSERT_TRUE(checked.device.endFrame().has_value());
            ASSERT_EQ(checked.device.frames().size(), 1u);
            EXPECT_TRUE(checked.device.frames()[0].empty());
            EXPECT_TRUE(checked.problems.empty()) << checked.problems.front();
        }
    }
}

TEST(RenderGraphTextureTest, TheFirstFailingImportIsReportedAheadOfAPassError)
{
    RenderGraph nullTwice;
    nullTwice.importTarget(TextureHandle{}, ResourceState::ShaderRead);
    nullTwice.importTarget(TextureHandle{}, ResourceState::ShaderRead);
    expectCompileMessage(nullTwice, kNullTextureMessage);

    RenderGraph repeatFirst;
    repeatFirst.importTarget(TestImage{1}, ResourceState::ShaderRead);
    repeatFirst.importTarget(TestImage{1}, ResourceState::ShaderRead);
    repeatFirst.importTarget(TextureHandle{}, ResourceState::ShaderRead);
    expectInvalidNaming(repeatFirst, "TestImage{1}", "imported twice");

    RenderGraph nullFirst;
    nullFirst.importTarget(TextureHandle{}, ResourceState::ShaderRead);
    nullFirst.importTarget(TestImage{1}, ResourceState::ShaderRead);
    nullFirst.importTarget(TestImage{1}, ResourceState::ShaderRead);
    expectCompileMessage(nullFirst, kNullTextureMessage);

    RenderGraph badPass;
    badPass.importTarget(TextureHandle{}, ResourceState::ShaderRead);
    badPass.addPass(pass("", 0, ResourceId{7}));
    expectCompileMessage(badPass, kNullTextureMessage);
}

namespace
{
    // What execute records for a graph, in a frame of its own.
    std::vector<RecordedCommand> executedFrame(CheckedFakeDevice &checked, RenderGraph &graph)
    {
        const auto frame = checked.device.beginFrame();
        EXPECT_TRUE(frame.has_value());
        if (!frame)
        {
            return {};
        }
        const auto result = graph.execute(**frame);
        EXPECT_TRUE(result.has_value()) << (result.has_value() ? "" : result.error().message);
        EXPECT_TRUE(checked.device.endFrame().has_value());
        return checked.device.frames().back();
    }

    // Three passes that use everything a pass has: clears, depth that is stored and loaded, a read and record
    // callbacks, each counted in calls.
    void fillLargeFrame(RenderGraph &graph, const TextureTargets &targets, int &calls)
    {
        const ResourceId t = graph.importTarget(targets.color, ResourceState::ShaderRead);
        const ResourceId d = graph.importTarget(targets.depth, ResourceState::ShaderRead);
        const ResourceId swapChain = graph.importTarget(SwapChainImage{}, ResourceState::Undefined);
        const auto count = [&calls](CommandList &) { ++calls; };
        constexpr std::array<float, 4> kRed{1, 0, 0, 1};

        // Added first though it runs last, so a frame of fewer passes fills the slot its reads and late order were in.
        PassDescription main = pass("the main pass, which reads t", 3, swapChain, kRed);
        main.reads = {t};
        main.record = count;
        graph.addPass(main);
        PassDescription view = pass("a view pass with a long name", 1, t, kRed);
        view.depth = DepthWrite{d, 0.25f};
        view.record = count;
        graph.addPass(view);
        PassDescription more = pass("more of the view, as long a name", 2, t);
        more.depth = DepthWrite{d, 0};
        more.record = count;
        graph.addPass(more);
    }
} // namespace

TEST(RenderGraphReuseTest, AClearedGraphFilledWithFewerPassesKeepsNothingOfTheFirstFrame)
{
    CheckedFakeDevice checked;
    const TextureTargets targets = createTextureTargets(checked.device);
    int calls = 0;
    RenderGraph graph;
    fillLargeFrame(graph, targets, calls);
    executedFrame(checked, graph);
    ASSERT_EQ(calls, 3);

    graph.clear();
    const ResourceId swapChain = graph.importTarget(SwapChainImage{}, ResourceState::Undefined);
    graph.addPass(pass("x", 0, swapChain));
    graph.addPass(pass("y", 1, swapChain));

    const ColorTarget first{LoadOp::DontCare, StoreOp::Store, {0, 0, 0, 1}};
    const ColorTarget second{LoadOp::Load, StoreOp::Store, {0, 0, 0, 1}};
    const Barrier toColor{SwapChainImage{}, ResourceState::Undefined, ResourceState::ColorAttachment};
    const Barrier again{SwapChainImage{}, ResourceState::ColorAttachment, ResourceState::ColorAttachment};

    const auto compiled = graph.compile();
    ASSERT_TRUE(compiled.has_value());
    ASSERT_EQ(compiled->passes.size(), 2u);
    EXPECT_EQ(compiled->passes[0].name, "x");
    EXPECT_EQ(compiled->passes[1].name, "y");

    // execute compiles into the storage of the first frame, which compile does not.
    const std::vector<RecordedCommand> expected{
        toColor, BeginRenderingCommand{first},  EndRenderingCommand{},
        again,   BeginRenderingCommand{second}, EndRenderingCommand{},
    };
    EXPECT_EQ(executedFrame(checked, graph), expected);
    EXPECT_EQ(calls, 3);
    EXPECT_TRUE(checked.problems.empty()) << checked.problems.front();
}

TEST(RenderGraphReuseTest, FillingAClearedGraphAgainRecordsTheSameFrame)
{
    CheckedFakeDevice checked;
    const TextureTargets targets = createTextureTargets(checked.device);
    int calls = 0;
    RenderGraph graph;
    fillLargeFrame(graph, targets, calls);
    const std::vector<RecordedCommand> first = executedFrame(checked, graph);

    for (int i = 0; i < 2; ++i)
    {
        graph.clear();
        fillLargeFrame(graph, targets, calls);
        EXPECT_EQ(executedFrame(checked, graph), first);
    }
    EXPECT_EQ(calls, 9);
    EXPECT_TRUE(checked.problems.empty()) << checked.problems.front();
}

TEST(RenderGraphReuseTest, AGraphThatGrowsAfterASmallerFrameRecordsWhatANewGraphDoes)
{
    CheckedFakeDevice checked;
    const TextureTargets targets = createTextureTargets(checked.device);
    int calls = 0;
    RenderGraph fresh;
    fillLargeFrame(fresh, targets, calls);
    const std::vector<RecordedCommand> expected = executedFrame(checked, fresh);

    RenderGraph reused;
    const ResourceId swapChain = reused.importTarget(SwapChainImage{}, ResourceState::Undefined);
    reused.addPass(pass("small", 0, swapChain));
    executedFrame(checked, reused);
    reused.clear();
    fillLargeFrame(reused, targets, calls);

    EXPECT_EQ(executedFrame(checked, reused), expected);
    EXPECT_TRUE(checked.problems.empty()) << checked.problems.front();
}

TEST(RenderGraphReuseTest, ANameAnEarlierFrameUsedAtALaterPositionIsNotUsedTwice)
{
    CheckedFakeDevice checked;
    RenderGraph graph;
    for (const auto &[one, two] : {std::pair{"a", "b"}, std::pair{"b", "a"}})
    {
        graph.clear();
        const ResourceId image = graph.importTarget(SwapChainImage{}, ResourceState::Undefined);
        graph.addPass(pass(one, 0, image));
        graph.addPass(pass(two, 1, image));
        executedFrame(checked, graph);
    }
    EXPECT_TRUE(checked.problems.empty()) << checked.problems.front();
}

TEST(RenderGraphReuseTest, AFailedExecuteLeavesNothingBehindForTheNextFrame)
{
    CheckedFakeDevice checked;
    const TextureTargets targets = createTextureTargets(checked.device);
    int calls = 0;
    RenderGraph fresh;
    fillLargeFrame(fresh, targets, calls);
    const std::vector<RecordedCommand> expected = executedFrame(checked, fresh);

    // It fails at its last pass, after the passes before it were compiled.
    RenderGraph graph;
    fillLargeFrame(graph, targets, calls);
    graph.addPass(pass("bad", 9, ResourceId{7}));
    const auto frame = checked.device.beginFrame();
    ASSERT_TRUE(frame.has_value());
    EXPECT_FALSE(graph.execute(**frame).has_value());
    ASSERT_TRUE(checked.device.endFrame().has_value());
    EXPECT_TRUE(checked.device.frames().back().empty());

    graph.clear();
    fillLargeFrame(graph, targets, calls);
    EXPECT_EQ(executedFrame(checked, graph), expected);
    EXPECT_TRUE(checked.problems.empty()) << checked.problems.front();
}

TEST(RenderGraphReuseTest, AddPassCopiesSoOneDescriptionMayBeFilledAgain)
{
    RenderGraph graph;
    const ResourceId image = graph.importTarget(SwapChainImage{}, ResourceState::Undefined);
    const ResourceId test = graph.importTarget(TestImage{1}, ResourceState::ShaderRead);
    PassDescription description = pass("one", 0, image, kBlack);
    description.reads = {test};
    graph.addPass(description);
    description.name = "two";
    description.color.clear.reset();
    description.reads.clear();
    graph.addPass(description);

    const auto compiled = graph.compile();
    ASSERT_TRUE(compiled.has_value());
    ASSERT_EQ(compiled->passes.size(), 2u);
    EXPECT_EQ(compiled->passes[0].name, "one");
    EXPECT_EQ(compiled->passes[0].colorTarget.load, LoadOp::Clear);
    EXPECT_EQ(compiled->passes[1].name, "two");
    EXPECT_EQ(compiled->passes[1].colorTarget.load, LoadOp::Load);
}

TEST(RenderGraphReuseTest, ClearReleasesWhatTheRecordCallbacksCaptured)
{
    const auto captured = std::make_shared<int>(0);
    RenderGraph graph;
    const ResourceId image = graph.importTarget(SwapChainImage{}, ResourceState::Undefined);
    PassDescription description = pass("p", 0, image);
    description.record = [captured](CommandList &) {};
    graph.addPass(description);
    description.record = nullptr;
    ASSERT_EQ(captured.use_count(), 2);

    graph.clear();

    EXPECT_EQ(captured.use_count(), 1);
}

TEST(RenderGraphReuseTest, ManyPassesOfEqualOrderStillRunInTheOrderAdded)
{
    // Long enough that an unstable sort on `order` alone would mix them.
    RenderGraph graph;
    const ResourceId image = graph.importTarget(SwapChainImage{}, ResourceState::Undefined);
    for (int i = 0; i < 100; ++i)
    {
        graph.addPass(pass(std::to_string(i), i % 3, image));
    }

    const auto compiled = graph.compile();
    ASSERT_TRUE(compiled.has_value());
    std::vector<std::string> names;
    for (const CompiledPass &compiledPass : compiled->passes)
    {
        names.push_back(compiledPass.name);
    }
    std::vector<std::string> expected;
    for (int order = 0; order < 3; ++order)
    {
        for (int i = order; i < 100; i += 3)
        {
            expected.push_back(std::to_string(i));
        }
    }
    EXPECT_EQ(names, expected);
}

namespace
{
    // The graph has no pass and no import, and room for none.
    void expectEmptyWithLimitsOfZero(RenderGraph &graph)
    {
        const auto empty = graph.compile();
        ASSERT_TRUE(empty.has_value()) << empty.error().message;
        EXPECT_TRUE(empty->passes.empty());

        EXPECT_EQ(graph.importTarget(SwapChainImage{}, ResourceState::Undefined), ResourceId{UINT32_MAX});
        expectCompileMessage(graph, "compile: the graph was given 1 imports, above its limit of 0");
        graph.clear();
        PassDescription nameless;
        graph.addPass(nameless);
        expectCompileMessage(graph, "compile: the graph was given 1 passes, above its limit of 0");
        graph.clear();
        EXPECT_TRUE(graph.compile().has_value());
    }

    void expectFirstGraphsPasses(const RenderGraph &graph)
    {
        const auto compiled = graph.compile();
        ASSERT_TRUE(compiled.has_value()) << compiled.error().message;
        ASSERT_EQ(compiled->passes.size(), 2u);
        EXPECT_EQ(compiled->passes[0].name, "b");
        EXPECT_EQ(compiled->passes[1].name, "a");
    }
} // namespace

TEST(RenderGraphReuseTest, AMovedFromGraphIsEmptyWithLimitsOfZeroAndTheOtherHasItsPassesAndLimits)
{
    static_assert(!std::is_copy_constructible_v<RenderGraph> && !std::is_copy_assignable_v<RenderGraph>);

    RenderGraph graph = firstGraph();
    RenderGraph constructed = std::move(graph);
    expectEmptyWithLimitsOfZero(graph);
    expectFirstGraphsPasses(constructed);

    RenderGraph assigned({.passes = 1, .imports = 1, .reads = 0, .nameBytes = 5});
    assigned.addPass(pass("lost", 0, assigned.importTarget(SwapChainDepth{}, ResourceState::Undefined)));
    assigned = std::move(constructed);
    expectEmptyWithLimitsOfZero(constructed);
    expectFirstGraphsPasses(assigned);

    // It has the limits of the graph it took, and room for them.
    CheckedFakeDevice checked;
    const TextureTargets targets = createTextureTargets(checked.device);
    int calls = 0;
    assigned.clear();
    fillLargeFrame(assigned, targets, calls);
    EXPECT_FALSE(executedFrame(checked, assigned).empty());
    EXPECT_EQ(calls, 3);
    EXPECT_TRUE(checked.problems.empty()) << checked.problems.front();
}

namespace
{
    constexpr GraphLimits kSmall{.passes = 2, .imports = 2, .reads = 1, .nameBytes = 8};

    // compile gives that message, and execute it too, recording nothing.
    void expectRefusedWith(RenderGraph &graph, const std::string_view message)
    {
        expectCompileMessage(graph, message);

        CheckedFakeDevice checked;
        const auto frame = checked.device.beginFrame();
        ASSERT_TRUE(frame.has_value());
        const auto result = graph.execute(**frame);
        ASSERT_FALSE(result.has_value());
        EXPECT_EQ(result.error().code, ngen::ErrorCode::InvalidArgument);
        EXPECT_EQ(result.error().message, message);
        ASSERT_TRUE(checked.device.endFrame().has_value());
        ASSERT_EQ(checked.device.frames().size(), 1u);
        EXPECT_TRUE(checked.device.frames()[0].empty());
        EXPECT_TRUE(checked.problems.empty()) << checked.problems.front();
    }

    // Clears the graph, which has kSmall's limits, then fills it with a frame that uses each of them exactly.
    void expectExactFrameCompiles(RenderGraph &graph)
    {
        graph.clear();
        const ResourceId image = graph.importTarget(SwapChainImage{}, ResourceState::Undefined);
        const ResourceId test = graph.importTarget(TestImage{1}, ResourceState::Undefined);
        graph.addPass(pass("four", 0, test));
        PassDescription reader = pass("more", 1, image);
        reader.reads = {test};
        graph.addPass(reader);

        const auto compiled = graph.compile();
        ASSERT_TRUE(compiled.has_value()) << compiled.error().message;
        ASSERT_EQ(compiled->passes.size(), 2u);
        EXPECT_EQ(compiled->passes[0].name, "four");
        EXPECT_EQ(compiled->passes[1].name, "more");
        EXPECT_EQ(compiled->passes[1].barriers,
                  (std::vector<Barrier>{{SwapChainImage{}, ResourceState::Undefined, ResourceState::ColorAttachment},
                                        {TestImage{1}, ResourceState::ColorAttachment, ResourceState::ShaderRead}}));
    }
} // namespace

TEST(RenderGraphLimitsTest, AGraphMadeWithoutLimitsHas128PassesAndImports256ReadsAnd4096NameBytes)
{
    EXPECT_EQ(GraphLimits{}, (GraphLimits{.passes = 128, .imports = 128, .reads = 256, .nameBytes = 4096}));

    RenderGraph graph;
    const ResourceId image = graph.importTarget(SwapChainImage{}, ResourceState::Undefined);
    for (int i = 0; i < 128; ++i)
    {
        graph.addPass(pass(std::to_string(i), 0, image));
    }
    ASSERT_TRUE(graph.compile().has_value());
    graph.addPass(pass("one more", 0, image));
    expectCompileMessage(graph, "compile: the graph was given 129 passes, above its limit of 128");
}

TEST(RenderGraphLimitsTest, APassPastTheLimitIsRefusedUntilTheGraphIsCleared)
{
    RenderGraph graph(kSmall);
    const ResourceId image = graph.importTarget(SwapChainImage{}, ResourceState::Undefined);
    for (const char *const name : {"a", "b", "c"})
    {
        graph.addPass(pass(name, 0, image));
    }
    expectRefusedWith(graph, "compile: the graph was given 3 passes, above its limit of 2");
    expectExactFrameCompiles(graph);
}

TEST(RenderGraphLimitsTest, AnImportPastTheLimitGetsAnUnissuedIdAndIsRefusedUntilTheGraphIsCleared)
{
    RenderGraph graph(kSmall);
    EXPECT_EQ(graph.importTarget(SwapChainImage{}, ResourceState::Undefined), ResourceId{0});
    EXPECT_EQ(graph.importTarget(TestImage{1}, ResourceState::Undefined), ResourceId{1});
    EXPECT_EQ(graph.importTarget(TestImage{2}, ResourceState::Undefined), ResourceId{UINT32_MAX});
    graph.addPass(pass("p", 0, ResourceId{0}));
    expectRefusedWith(graph, "compile: the graph was given 3 imports, above its limit of 2");
    expectExactFrameCompiles(graph);
}

TEST(RenderGraphLimitsTest, ReadsPastTheLimitOverEveryPassAreRefusedUntilTheGraphIsCleared)
{
    RenderGraph graph(kSmall);
    const ResourceId image = graph.importTarget(SwapChainImage{}, ResourceState::Undefined);
    const ResourceId test = graph.importTarget(TestImage{1}, ResourceState::ShaderRead);
    for (const char *const name : {"a", "b"})
    {
        PassDescription reader = pass(name, 0, image);
        reader.reads = {test};
        graph.addPass(reader);
    }
    expectRefusedWith(graph, "compile: the graph was given 2 reads, above its limit of 1");
    expectExactFrameCompiles(graph);
}

TEST(RenderGraphLimitsTest, NamesPastTheLimitOverEveryPassAreRefusedUntilTheGraphIsCleared)
{
    RenderGraph graph(kSmall);
    const ResourceId image = graph.importTarget(SwapChainImage{}, ResourceState::Undefined);
    graph.addPass(pass("abcde", 0, image));
    graph.addPass(pass("fghi", 1, image));
    expectRefusedWith(graph, "compile: the graph was given 9 bytes of pass names, above its limit of 8");
    expectExactFrameCompiles(graph);
}

TEST(RenderGraphLimitsTest, WhatIsLeftOutIsCountedInFull)
{
    // The reads and name of a pass that is left out count, and so do those of the passes after it.
    RenderGraph graph({.passes = 9, .imports = 9, .reads = 1, .nameBytes = 4});
    const ResourceId image = graph.importTarget(SwapChainImage{}, ResourceState::Undefined);
    const ResourceId test = graph.importTarget(TestImage{1}, ResourceState::ShaderRead);
    PassDescription large = pass("abc", 0, image);
    large.reads = {test, test, test};
    graph.addPass(large);
    PassDescription small = pass("de", 0, image);
    small.reads = {test};
    graph.addPass(small);
    expectCompileMessage(graph, "compile: the graph was given 4 reads, above its limit of 1");

    graph.clear();
    graph.addPass(pass("abcdef", 0, image));
    graph.addPass(pass("g", 0, image));
    expectCompileMessage(graph, "compile: the graph was given 7 bytes of pass names, above its limit of 4");

    RenderGraph none({.passes = 0, .imports = 0, .reads = 9, .nameBytes = 9});
    for (int i = 0; i < 5; ++i)
    {
        none.importTarget(TestImage{1}, ResourceState::Undefined);
    }
    expectCompileMessage(none, "compile: the graph was given 5 imports, above its limit of 0");
    for (int i = 0; i < 3; ++i)
    {
        none.addPass(pass("p", 0, image));
    }
    expectCompileMessage(none, "compile: the graph was given 3 passes, above its limit of 0");
}

TEST(RenderGraphLimitsTest, LimitsAreCheckedInOrderAndBeforeAnythingElse)
{
    // Each graph is over one limit fewer than the one before, and each imports a null texture and has a nameless pass
    // of an unissued target.
    const std::array<std::pair<GraphLimits, std::string_view>, 5> expected{{
        {{.passes = 0, .imports = 0, .reads = 0, .nameBytes = 0},
         "compile: the graph was given 2 passes, above its limit of 0"},
        {{.passes = 2, .imports = 0, .reads = 0, .nameBytes = 0},
         "compile: the graph was given 1 imports, above its limit of 0"},
        {{.passes = 2, .imports = 1, .reads = 0, .nameBytes = 0},
         "compile: the graph was given 1 reads, above its limit of 0"},
        {{.passes = 2, .imports = 1, .reads = 1, .nameBytes = 0},
         "compile: the graph was given 3 bytes of pass names, above its limit of 0"},
        {{.passes = 2, .imports = 1, .reads = 1, .nameBytes = 3}, kNullTextureMessage},
    }};
    for (const auto &[limits, message] : expected)
    {
        RenderGraph graph(limits);
        graph.importTarget(TextureHandle{}, ResourceState::ShaderRead);
        PassDescription reader = pass("", 0, ResourceId{7});
        reader.reads = {ResourceId{7}};
        graph.addPass(reader);
        graph.addPass(pass("abc", 0, ResourceId{7}));
        expectCompileMessage(graph, message);
    }
}

TEST(RenderGraphLimitsTest, APassPastAnyLimitIsLeftOutWhole)
{
    const auto captured = std::make_shared<int>(0);
    PassDescription description = pass("abcd", 0, ResourceId{0});
    description.reads = {ResourceId{1}, ResourceId{1}};
    description.record = [captured](CommandList &) {};
    ASSERT_EQ(captured.use_count(), 2);

    for (const GraphLimits &limits : {GraphLimits{.passes = 0, .imports = 2, .reads = 2, .nameBytes = 4},
                                      GraphLimits{.passes = 1, .imports = 2, .reads = 1, .nameBytes = 4},
                                      GraphLimits{.passes = 1, .imports = 2, .reads = 2, .nameBytes = 3}})
    {
        RenderGraph graph(limits);
        graph.addPass(description);
        EXPECT_EQ(captured.use_count(), 2); // the graph kept no copy of the callback
    }
    RenderGraph room({.passes = 1, .imports = 2, .reads = 2, .nameBytes = 4});
    room.addPass(description);
    EXPECT_EQ(captured.use_count(), 3);
}

namespace
{
    // Counts what is recorded onto it, and allocates nothing.
    class CountingCommandList final : public CommandList
    {
    public:
        void barrier(const Barrier &) override { ++barriers; }
        void beginRendering(const ColorTarget &, const DepthTarget *) override { ++passes; }
        void endRendering() override {}
        void setViewport(float, float, float, float, float, float) override {}
        void setScissor(int32_t, int32_t, uint32_t, uint32_t) override {}
        void bindPipeline(PipelineHandle) override {}
        void bindVertexBuffer(uint32_t, BufferHandle, uint64_t) override {}
        void bindIndexBuffer(BufferHandle, IndexType, uint64_t) override {}
        void bindGroup(BindingSlot, BindGroupHandle) override {}
        void pushConstants(std::span<const std::byte>) override {}
        void draw(uint32_t, uint32_t, uint32_t, uint32_t) override { ++draws; }
        void drawIndexed(uint32_t, uint32_t, uint32_t, int32_t, uint32_t) override {}

        size_t barriers = 0;
        size_t passes = 0;
        size_t draws = 0;
    };

    // One frame's imports and passes, made ahead of the count. A pass names its targets by their places in `imports`,
    // which are the ids a cleared graph gives them.
    struct PreparedFrame
    {
        std::vector<std::pair<BarrierTarget, ResourceState>> imports;
        std::vector<PassDescription> passes;
    };

    // Clears the graph, fills it with the frame and executes it, and gives how many allocations that made.
    size_t allocationsOf(RenderGraph &graph, const PreparedFrame &frame, CommandList &commands)
    {
        bool executed = false;
        const size_t count = allocationsDuring([&] {
            graph.clear();
            for (const auto &[target, state] : frame.imports)
            {
                graph.importTarget(target, state);
            }
            for (const PassDescription &description : frame.passes)
            {
                graph.addPass(description);
            }
            executed = graph.execute(commands).has_value();
        });
        EXPECT_TRUE(executed);
        return count;
    }
} // namespace

TEST(RenderGraphAllocationTest, FramesOfAnyShapeWithinTheLimitsAllocateNothingFromTheFirstOn)
{
    ASSERT_EQ(allocationsDuring([] { ::operator delete(::operator new(1)); }), 1u);

    const TextureHandle color{1, 1};
    const TextureHandle depth{2, 1};
    const TextureHandle sampled{3, 1};
    const auto draw = [](CommandList &commands) { commands.draw(3); };

    // Three passes: two to textures, with depth, then one to the swap chain image that reads the first's colour.
    PreparedFrame first{{{color, ResourceState::ShaderRead},
                         {depth, ResourceState::ShaderRead},
                         {SwapChainImage{}, ResourceState::Undefined},
                         {sampled, ResourceState::ShaderRead}},
                        {pass("view", 1, ResourceId{0}, kBlack), pass("more", 2, ResourceId{0}),
                         pass("main", 3, ResourceId{2}, kBlack)}};
    first.passes[0].depth = DepthWrite{ResourceId{1}};
    first.passes[1].depth = DepthWrite{ResourceId{1}};
    first.passes[2].reads = {ResourceId{0}};

    // Two passes, the second with a longer name and more reads than any of the first frame's.
    PreparedFrame second{first.imports,
                         {pass("view", 1, ResourceId{0}, kBlack),
                          pass(std::string(100, 'n'), 2, ResourceId{2}, kBlack)}};
    second.passes[1].reads = {ResourceId{0}, ResourceId{1}, ResourceId{3}};
    for (PreparedFrame *const frame : {&first, &second})
    {
        for (PassDescription &description : frame->passes)
        {
            description.record = draw;
        }
    }

    // Exactly what the two frames need between them.
    RenderGraph graph({.passes = 3, .imports = 4, .reads = 3, .nameBytes = 104});
    CountingCommandList commands;
    EXPECT_EQ(allocationsOf(graph, first, commands), 0u);
    EXPECT_EQ(commands.passes, 3u);
    EXPECT_EQ(commands.draws, 3u);
    EXPECT_EQ(commands.barriers, 6u); // two for each pass
    EXPECT_EQ(allocationsOf(graph, second, commands), 0u);
    EXPECT_EQ(commands.passes, 5u);
    EXPECT_EQ(commands.draws, 5u);
    EXPECT_EQ(commands.barriers, 6u + 3u); // one for "view", then the swap chain image's and the read of "view"'s
}

TEST(RenderGraphAllocationTest, AFrameOfNearlyTheMostBarriersAllocatesNothing)
{
    // Each pass writes the two images the pass before it read, and reads the two that pass wrote, so each of the 4 has
    // a barrier in every pass, and the first pass also reads an image that no pass writes: 4 barriers for each pass and
    // one more, where a graph has room for 4 for each pass and one for each import.
    constexpr size_t kPasses = 6;
    PreparedFrame frame{{{TextureHandle{1, 1}, ResourceState::ShaderRead},
                         {TextureHandle{2, 1}, ResourceState::ShaderRead},
                         {TextureHandle{3, 1}, ResourceState::ColorAttachment},
                         {TextureHandle{4, 1}, ResourceState::DepthAttachment},
                         {TextureHandle{5, 1}, ResourceState::ColorAttachment}},
                        {}};
    for (uint32_t i = 0; i < kPasses; ++i)
    {
        const uint32_t written = i % 2 * 2;
        const uint32_t read = 2 - written;
        PassDescription description = pass(std::to_string(i), 0, ResourceId{written});
        description.depth = DepthWrite{ResourceId{written + 1}};
        description.reads = {ResourceId{read}, ResourceId{read + 1}};
        frame.passes.push_back(description);
    }
    frame.passes[0].reads.push_back(ResourceId{4});

    RenderGraph graph({.passes = kPasses, .imports = 5, .reads = 2 * kPasses + 1, .nameBytes = kPasses});
    CountingCommandList commands;
    EXPECT_EQ(allocationsOf(graph, frame, commands), 0u);
    EXPECT_EQ(commands.barriers, 4 * kPasses + 1);
}
