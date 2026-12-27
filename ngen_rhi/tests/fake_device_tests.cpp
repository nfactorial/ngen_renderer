// Spec: rhi-fake. Behaviour changes go through it.
#include <ngen/rhi/fake_device.h>

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <iterator>
#include <limits>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <vector>

using namespace ngen::rhi;
using ngen::platform::NativeWindow;
using ngen::platform::PixelSize;
using ngen::platform::Win32Handles;

namespace
{
    struct Message
    {
        Severity severity;
        std::string text;
    };

    const std::array<std::byte, 4> kBytecode{};

    class FakeDeviceTest : public ::testing::Test
    {
    protected:
        FakeDeviceTest()
            : device([this] {
                  DeviceDescription description;
                  description.messageSink = [this](const Severity severity, const std::string_view text) {
                      messages.push_back({severity, std::string(text)});
                  };
                  return FakeDevice(std::move(description));
              }())
        {
        }

        size_t errorCount() const
        {
            size_t count = 0;
            for (const Message &message : messages)
            {
                count += message.severity == Severity::Error ? 1 : 0;
            }
            return count;
        }

        void attach(const PixelSize size = {640, 480})
        {
            ASSERT_TRUE(device.attachWindow(NativeWindow{Win32Handles{}}, size).has_value());
        }

        // Begins a frame; nullptr (after a reported failure) when no command list came back.
        CommandList *begin()
        {
            auto frame = device.beginFrame();
            EXPECT_TRUE(frame.has_value());
            return frame.value_or(nullptr);
        }

        ShaderHandle makeShader()
        {
            auto shader = device.createShader(ShaderDescription{kBytecode});
            EXPECT_TRUE(shader.has_value());
            return shader.value_or(ShaderHandle{});
        }

        PipelineHandle makePipeline()
        {
            GraphicsPipelineDescription description;
            description.vertex = {makeShader(), "main"};
            description.fragment = {makeShader(), "main"};
            description.bindings = {{0, 12}};
            description.attributes = {{0, 0, Format::R32G32B32Float, 0}};
            auto pipeline = device.createPipeline(description);
            EXPECT_TRUE(pipeline.has_value());
            return pipeline.value_or(PipelineHandle{});
        }

        PipelineHandle makeDepthPipeline(const DepthState depth)
        {
            GraphicsPipelineDescription description;
            description.vertex = {makeShader(), "main"};
            description.fragment = {makeShader(), "main"};
            description.depth = depth;
            auto pipeline = device.createPipeline(description);
            EXPECT_TRUE(pipeline.has_value());
            return pipeline.value_or(PipelineHandle{});
        }

        BufferHandle makeBuffer(const uint64_t size = 64, const BufferUsage usage = BufferUsage::Vertex)
        {
            auto buffer = device.createBuffer(BufferDescription{size, usage});
            EXPECT_TRUE(buffer.has_value());
            return buffer.value_or(BufferHandle{});
        }

        std::vector<Message> messages;
        FakeDevice device;
    };
} // namespace

// Resource creation and its validation

TEST_F(FakeDeviceTest, CreateBufferWithInvalidDescriptionIsInvalidArgumentNamingField)
{
    const auto result = device.createBuffer(BufferDescription{0, BufferUsage::Vertex});
    ASSERT_FALSE(result.has_value());
    EXPECT_EQ(result.error().code, ngen::ErrorCode::InvalidArgument);
    EXPECT_NE(result.error().message.find("size"), std::string::npos);
    EXPECT_EQ(device.liveBuffers(), 0u);
}

TEST_F(FakeDeviceTest, CreateBufferWithEmptyUsageIsInvalidArgumentNamingField)
{
    const auto result = device.createBuffer(BufferDescription{16, static_cast<BufferUsage>(0)});
    ASSERT_FALSE(result.has_value());
    EXPECT_EQ(result.error().code, ngen::ErrorCode::InvalidArgument);
    EXPECT_NE(result.error().message.find("usage"), std::string::npos);
}

TEST_F(FakeDeviceTest, CreatePipelineWithDuplicateLocationIsInvalidArgumentNamingField)
{
    GraphicsPipelineDescription description;
    description.vertex = {makeShader(), "main"};
    description.fragment = {makeShader(), "main"};
    description.bindings = {{0, 24}};
    description.attributes = {{0, 0, Format::R32G32Float, 0}, {0, 0, Format::R32G32Float, 8}};

    const auto result = device.createPipeline(description);
    ASSERT_FALSE(result.has_value());
    EXPECT_EQ(result.error().code, ngen::ErrorCode::InvalidArgument);
    EXPECT_NE(result.error().message.find("attributes[1].location"), std::string::npos);
}

TEST_F(FakeDeviceTest, CreateShaderWithEmptyBytecodeIsInvalidArgument)
{
    const auto result = device.createShader(ShaderDescription{});
    ASSERT_FALSE(result.has_value());
    EXPECT_EQ(result.error().code, ngen::ErrorCode::InvalidArgument);
    EXPECT_NE(result.error().message.find("bytecode"), std::string::npos);
}

TEST_F(FakeDeviceTest, CreatePipelineNamingMissingBindingIsInvalidArgument)
{
    GraphicsPipelineDescription description;
    description.vertex = {makeShader(), "main"};
    description.fragment = {makeShader(), "main"};
    description.bindings = {{0, 12}};
    description.attributes = {{0, 1, Format::R32G32B32Float, 0}};

    const auto result = device.createPipeline(description);
    ASSERT_FALSE(result.has_value());
    EXPECT_EQ(result.error().code, ngen::ErrorCode::InvalidArgument);
    EXPECT_NE(result.error().message.find("attributes[0].binding"), std::string::npos);
    EXPECT_EQ(device.livePipelines(), 0u);
}

TEST_F(FakeDeviceTest, CreatePipelineWithNullOrStaleShaderIsInvalidArgument)
{
    const ShaderHandle live = makeShader();
    const ShaderHandle stale = makeShader();
    device.destroy(stale);

    GraphicsPipelineDescription description;
    description.vertex = {live, "main"};
    description.fragment = {ShaderHandle{}, "main"};
    auto result = device.createPipeline(description);
    ASSERT_FALSE(result.has_value());
    EXPECT_EQ(result.error().code, ngen::ErrorCode::InvalidArgument);

    description.fragment = {stale, "main"};
    result = device.createPipeline(description);
    ASSERT_FALSE(result.has_value());
    EXPECT_EQ(result.error().code, ngen::ErrorCode::InvalidArgument);

    description.fragment = {live, "main"};
    EXPECT_TRUE(device.createPipeline(description).has_value());
}

TEST_F(FakeDeviceTest, WriteBufferInRangeSucceeds)
{
    const BufferHandle buffer = makeBuffer(8);
    const std::array<std::byte, 4> data{};
    EXPECT_TRUE(device.writeBuffer(buffer, 4, data).has_value());
}

TEST_F(FakeDeviceTest, WriteBufferPastTheEndIsInvalidArgument)
{
    const BufferHandle buffer = makeBuffer(8);
    const std::array<std::byte, 4> data{};
    const auto result = device.writeBuffer(buffer, 5, data);
    ASSERT_FALSE(result.has_value());
    EXPECT_EQ(result.error().code, ngen::ErrorCode::InvalidArgument);

    EXPECT_FALSE(device.writeBuffer(buffer, UINT64_MAX, data).has_value());
}

TEST_F(FakeDeviceTest, WriteBufferToStaleHandleIsInvalidArgument)
{
    const BufferHandle buffer = makeBuffer();
    device.destroy(buffer);
    const std::array<std::byte, 4> data{};
    const auto result = device.writeBuffer(buffer, 0, data);
    ASSERT_FALSE(result.has_value());
    EXPECT_EQ(result.error().code, ngen::ErrorCode::InvalidArgument);
}

// Frames and the swap chain

TEST_F(FakeDeviceTest, BeginFrameReturnsNullptrBeforeAttachWindow)
{
    const auto frame = device.beginFrame();
    ASSERT_TRUE(frame.has_value());
    EXPECT_EQ(*frame, nullptr);
    EXPECT_EQ(device.swapChainSize(), (PixelSize{0, 0}));
    EXPECT_EQ(errorCount(), 0u);
}

TEST_F(FakeDeviceTest, AttachWindowTwiceIsInvalidArgument)
{
    attach();
    const auto result = device.attachWindow(NativeWindow{Win32Handles{}}, PixelSize{10, 10});
    ASSERT_FALSE(result.has_value());
    EXPECT_EQ(result.error().code, ngen::ErrorCode::InvalidArgument);
}

TEST_F(FakeDeviceTest, BeginFrameWithZeroSizedWindowReturnsNullptr)
{
    attach({0, 0});
    const auto frame = device.beginFrame();
    ASSERT_TRUE(frame.has_value());
    EXPECT_EQ(*frame, nullptr);
}

TEST_F(FakeDeviceTest, ResizeAppliesAtTheNextBeginFrame)
{
    attach({640, 480});
    EXPECT_EQ(device.swapChainSize(), (PixelSize{640, 480}));

    device.onResized({800, 600});
    EXPECT_EQ(device.swapChainWindowSize(), (PixelSize{640, 480}));
    (void)begin();
    EXPECT_EQ(device.swapChainWindowSize(), (PixelSize{800, 600}));
    EXPECT_EQ(device.swapChainSize(), (PixelSize{800, 600}));
    ASSERT_TRUE(device.endFrame().has_value());
}

TEST_F(FakeDeviceTest, SurfaceTransformAppliesAtTheNextBeginFrameAndSwapsTheImageSize)
{
    attach({640, 480});
    device.setSurfaceTransform(SurfaceTransform::Rotate90);
    EXPECT_EQ(device.swapChainTransform(), SurfaceTransform::Identity);
    EXPECT_EQ(device.swapChainSize(), (PixelSize{640, 480}));
    EXPECT_EQ(device.swapChainWindowSize(), (PixelSize{640, 480}));

    (void)begin();
    EXPECT_EQ(device.swapChainTransform(), SurfaceTransform::Rotate90);
    EXPECT_EQ(device.swapChainSize(), (PixelSize{480, 640}));
    EXPECT_EQ(device.swapChainWindowSize(), (PixelSize{640, 480}));
    ASSERT_TRUE(device.endFrame().has_value());
    EXPECT_EQ(errorCount(), 0u);
}

TEST_F(FakeDeviceTest, Rotate180KeepsTheImageSizeAndRotate270SwapsIt)
{
    attach({640, 480});
    device.setSurfaceTransform(SurfaceTransform::Rotate180);
    (void)begin();
    EXPECT_EQ(device.swapChainTransform(), SurfaceTransform::Rotate180);
    EXPECT_EQ(device.swapChainSize(), (PixelSize{640, 480}));
    ASSERT_TRUE(device.endFrame().has_value());

    device.setSurfaceTransform(SurfaceTransform::Rotate270);
    (void)begin();
    EXPECT_EQ(device.swapChainTransform(), SurfaceTransform::Rotate270);
    EXPECT_EQ(device.swapChainSize(), (PixelSize{480, 640}));
    EXPECT_EQ(device.swapChainWindowSize(), (PixelSize{640, 480}));
    ASSERT_TRUE(device.endFrame().has_value());
}

TEST_F(FakeDeviceTest, WithNoWindowThereIsNoTransformAndBothSizesAreZero)
{
    device.setSurfaceTransform(SurfaceTransform::Rotate90);
    (void)device.beginFrame();
    EXPECT_EQ(device.swapChainTransform(), SurfaceTransform::Identity);
    EXPECT_EQ(device.swapChainSize(), (PixelSize{0, 0}));
    EXPECT_EQ(device.swapChainWindowSize(), (PixelSize{0, 0}));
}

TEST_F(FakeDeviceTest, WindowWithOneZeroDimensionHasNoSwapChain)
{
    attach({0, 480});
    EXPECT_EQ(device.swapChainSize(), (PixelSize{0, 0}));
    const auto frame = device.beginFrame();
    ASSERT_TRUE(frame.has_value());
    EXPECT_EQ(*frame, nullptr);
}

TEST_F(FakeDeviceTest, ResizeToZeroMakesBeginFrameReturnNullptr)
{
    attach();
    device.onResized({0, 0});
    const auto frame = device.beginFrame();
    ASSERT_TRUE(frame.has_value());
    EXPECT_EQ(*frame, nullptr);
}

TEST_F(FakeDeviceTest, SuspendThenResumeGatesBeginFrame)
{
    attach();
    device.onSuspended();
    auto frame = device.beginFrame();
    ASSERT_TRUE(frame.has_value());
    EXPECT_EQ(*frame, nullptr);
    EXPECT_EQ(device.swapChainSize(), (PixelSize{0, 0}));

    ASSERT_TRUE(device.onResumed(NativeWindow{Win32Handles{}}, PixelSize{320, 200}).has_value());
    (void)begin();
    EXPECT_EQ(device.swapChainSize(), (PixelSize{320, 200}));
}

TEST_F(FakeDeviceTest, SuspendWhileRecordingTakesEffectAtEndFrame)
{
    attach({640, 480});
    device.setSurfaceTransform(SurfaceTransform::Rotate90);
    CommandList *const commands = begin();
    ASSERT_NE(commands, nullptr);
    commands->beginRendering(ColorTarget{});

    device.onSuspended();
    EXPECT_EQ(device.swapChainSize(), (PixelSize{480, 640}));
    EXPECT_EQ(device.swapChainWindowSize(), (PixelSize{640, 480}));
    EXPECT_EQ(device.swapChainTransform(), SurfaceTransform::Rotate90);
    commands->endRendering();

    ASSERT_TRUE(device.endFrame().has_value());
    ASSERT_EQ(device.frames().size(), 1u);
    // The barrier, beginRendering, and the endRendering recorded after the suspend.
    ASSERT_EQ(device.frames()[0].size(), 3u);
    EXPECT_EQ(device.frames()[0].back(), RecordedCommand{EndRenderingCommand{}});
    EXPECT_EQ(device.swapChainSize(), (PixelSize{0, 0}));
    EXPECT_EQ(device.swapChainWindowSize(), (PixelSize{0, 0}));
    EXPECT_EQ(device.swapChainTransform(), SurfaceTransform::Identity);
    const auto frame = device.beginFrame();
    ASSERT_TRUE(frame.has_value());
    EXPECT_EQ(*frame, nullptr);
    EXPECT_TRUE(messages.empty());
}

TEST_F(FakeDeviceTest, SuspendWhileRecordingTakesEffectWhenEndFrameFails)
{
    attach({640, 480});
    ASSERT_NE(begin(), nullptr);

    device.onSuspended();
    EXPECT_EQ(device.swapChainSize(), (PixelSize{640, 480}));
    device.failNextEndFrame(ngen::makeError(ngen::ErrorCode::DeviceLost, "lost"));

    ASSERT_FALSE(device.endFrame().has_value());
    EXPECT_TRUE(device.frames().empty());
    EXPECT_EQ(device.swapChainSize(), (PixelSize{0, 0}));
    const auto frame = device.beginFrame();
    ASSERT_TRUE(frame.has_value());
    EXPECT_EQ(*frame, nullptr);
    EXPECT_TRUE(messages.empty());
}

TEST_F(FakeDeviceTest, ResumeWhileRecordingIsRefusedAndChangesNothing)
{
    attach({640, 480});
    ASSERT_NE(begin(), nullptr);

    const auto result = device.onResumed(NativeWindow{Win32Handles{}}, PixelSize{320, 200});
    ASSERT_FALSE(result.has_value());
    EXPECT_EQ(result.error().code, ngen::ErrorCode::InvalidArgument);
    EXPECT_EQ(result.error().message, "onResumed: called while a frame is being recorded");
    ASSERT_EQ(messages.size(), 1u);
    EXPECT_EQ(messages[0].severity, Severity::Error);
    EXPECT_EQ(messages[0].text, "onResumed: called while a frame is being recorded");
    EXPECT_EQ(device.swapChainSize(), (PixelSize{640, 480}));

    ASSERT_TRUE(device.endFrame().has_value());
    EXPECT_NE(begin(), nullptr);
    EXPECT_EQ(device.swapChainSize(), (PixelSize{640, 480}));
}

TEST_F(FakeDeviceTest, ResumeRefusedWhileRecordingLeavesTheWaitingSuspendInPlace)
{
    attach({640, 480});
    ASSERT_NE(begin(), nullptr);
    device.onSuspended();
    EXPECT_FALSE(device.onResumed(NativeWindow{Win32Handles{}}, PixelSize{320, 200}).has_value());
    EXPECT_EQ(errorCount(), 1u);
    EXPECT_EQ(device.swapChainSize(), (PixelSize{640, 480}));
    ASSERT_TRUE(device.endFrame().has_value());

    const auto frame = device.beginFrame();
    ASSERT_TRUE(frame.has_value());
    EXPECT_EQ(*frame, nullptr);

    ASSERT_TRUE(device.onResumed(NativeWindow{Win32Handles{}}, PixelSize{320, 200}).has_value());
    ASSERT_NE(begin(), nullptr);
    EXPECT_EQ(device.swapChainSize(), (PixelSize{320, 200}));
    // The suspend was used up by the first endFrame.
    ASSERT_TRUE(device.endFrame().has_value());
    EXPECT_EQ(device.swapChainSize(), (PixelSize{320, 200}));
}

TEST_F(FakeDeviceTest, EndFrameWithNoOpenFrameSuspendsNothing)
{
    attach({640, 480});
    EXPECT_FALSE(device.endFrame().has_value());
    device.failNextEndFrame(ngen::makeError(ngen::ErrorCode::DeviceLost, "lost"));
    EXPECT_FALSE(device.endFrame().has_value());
    EXPECT_EQ(device.swapChainSize(), (PixelSize{640, 480}));
    EXPECT_NE(begin(), nullptr);
}

TEST_F(FakeDeviceTest, ResumeWithoutAttachedWindowIsInvalidArgument)
{
    const auto result = device.onResumed(NativeWindow{Win32Handles{}}, PixelSize{320, 200});
    ASSERT_FALSE(result.has_value());
    EXPECT_EQ(result.error().code, ngen::ErrorCode::InvalidArgument);
}

TEST_F(FakeDeviceTest, BeginFrameWhileRecordingReportsErrorAndReturnsInvalidArgument)
{
    attach();
    (void)begin();
    const auto result = device.beginFrame();
    ASSERT_FALSE(result.has_value());
    EXPECT_EQ(result.error().code, ngen::ErrorCode::InvalidArgument);
    ASSERT_EQ(messages.size(), 1u);
    EXPECT_EQ(messages[0].severity, Severity::Error);
}

TEST_F(FakeDeviceTest, EndFrameWithoutFrameReportsErrorAndReturnsInvalidArgument)
{
    attach();
    const auto result = device.endFrame();
    ASSERT_FALSE(result.has_value());
    EXPECT_EQ(result.error().code, ngen::ErrorCode::InvalidArgument);
    ASSERT_EQ(messages.size(), 1u);
    EXPECT_EQ(messages[0].severity, Severity::Error);
}

// Recording

TEST_F(FakeDeviceTest, RecordedFrameHoldsExactlyTheCallsWithTheirArguments)
{
    attach();
    const PipelineHandle pipeline = makePipeline();
    const BufferHandle buffer = makeBuffer();

    CommandList *const commands = begin();
    ASSERT_NE(commands, nullptr);
    commands->beginRendering(ColorTarget{});
    commands->bindPipeline(pipeline);
    commands->bindVertexBuffer(0, buffer);
    commands->draw(3);
    commands->endRendering();
    ASSERT_TRUE(device.endFrame().has_value());

    ASSERT_EQ(device.frames().size(), 1u);
    const std::vector<RecordedCommand> expected{
        Barrier{SwapChainImage{}, ResourceState::Undefined, ResourceState::ColorAttachment},
        BeginRenderingCommand{ColorTarget{}},
        BindPipelineCommand{pipeline},
        BindVertexBufferCommand{0, buffer, 0},
        DrawCommand{3, 1, 0, 0},
        EndRenderingCommand{},
    };
    EXPECT_EQ(device.frames()[0], expected);
    EXPECT_TRUE(messages.empty());
}

TEST_F(FakeDeviceTest, ViewportAndScissorAreRecordedWithTheirArguments)
{
    attach();
    CommandList *const commands = begin();
    ASSERT_NE(commands, nullptr);
    commands->beginRendering(ColorTarget{LoadOp::Clear, StoreOp::Store, {1, 0, 0, 1}});
    commands->setViewport(1, 2, 3, 4);
    commands->setScissor(5, 6, 7, 8);
    commands->endRendering();
    ASSERT_TRUE(device.endFrame().has_value());

    const std::vector<RecordedCommand> expected{
        Barrier{SwapChainImage{}, ResourceState::Undefined, ResourceState::ColorAttachment},
        BeginRenderingCommand{ColorTarget{LoadOp::Clear, StoreOp::Store, {1, 0, 0, 1}}},
        SetViewportCommand{1, 2, 3, 4, 0, 1},
        SetScissorCommand{5, 6, 7, 8},
        EndRenderingCommand{},
    };
    EXPECT_EQ(device.frames()[0], expected);
}

// Acceptance: setScissor(-1, 0, 4, 4) records nothing and sends one Error message; a negative y is refused too.
TEST_F(FakeDeviceTest, SetScissorWithANegativeXOrYRecordsNothingAndSendsOneError)
{
    attach();
    CommandList *const commands = begin();
    ASSERT_NE(commands, nullptr);
    commands->setScissor(-1, 0, 4, 4);
    ASSERT_EQ(messages.size(), 1u);
    EXPECT_EQ(messages[0].severity, Severity::Error);
    EXPECT_NE(messages[0].text.find("setScissor"), std::string::npos) << messages[0].text;
    commands->setScissor(0, -1, 4, 4);
    EXPECT_EQ(errorCount(), 2u);
    ASSERT_TRUE(device.endFrame().has_value());

    EXPECT_TRUE(device.frames()[0].empty());
    EXPECT_EQ(messages.size(), 2u);
}

TEST_F(FakeDeviceTest, FramesAreKeptInOrder)
{
    attach();
    const PipelineHandle pipeline = makePipeline();
    const BufferHandle buffer = makeBuffer(72);
    for (const uint32_t count : {3u, 6u})
    {
        CommandList *const commands = begin();
        ASSERT_NE(commands, nullptr);
        commands->beginRendering(ColorTarget{});
        commands->bindPipeline(pipeline);
        commands->bindVertexBuffer(0, buffer);
        commands->draw(count);
        commands->endRendering();
        ASSERT_TRUE(device.endFrame().has_value());
        device.completeFrames();
    }

    ASSERT_EQ(device.frames().size(), 2u);
    EXPECT_EQ(std::get<DrawCommand>(device.frames()[0][4]).vertexCount, 3u);
    EXPECT_EQ(std::get<DrawCommand>(device.frames()[1][4]).vertexCount, 6u);
}

TEST_F(FakeDeviceTest, DrawBeforeBeginRenderingRecordsNothingAndSendsOneError)
{
    attach();
    CommandList *const commands = begin();
    ASSERT_NE(commands, nullptr);
    commands->draw(3);
    ASSERT_TRUE(device.endFrame().has_value());

    EXPECT_TRUE(device.frames()[0].empty());
    ASSERT_EQ(messages.size(), 1u);
    EXPECT_EQ(messages[0].severity, Severity::Error);
}

TEST_F(FakeDeviceTest, BindCommandsOutsideRenderingAreSkippedWithAnError)
{
    attach();
    const PipelineHandle pipeline = makePipeline();
    const BufferHandle buffer = makeBuffer();
    CommandList *const commands = begin();
    ASSERT_NE(commands, nullptr);
    commands->bindPipeline(pipeline);
    commands->bindVertexBuffer(0, buffer);
    commands->beginRendering(ColorTarget{});
    commands->endRendering();
    commands->draw(3);
    ASSERT_TRUE(device.endFrame().has_value());

    EXPECT_EQ(device.frames()[0].size(), 3u); // only beginRendering (with its barrier) and endRendering
    EXPECT_EQ(errorCount(), 3u);
}

TEST_F(FakeDeviceTest, NullOrStaleHandlesSkipTheCommandWithAnErrorNamingIt)
{
    attach();
    const PipelineHandle stalePipeline = makePipeline();
    const BufferHandle staleBuffer = makeBuffer();
    device.destroy(stalePipeline);
    device.destroy(staleBuffer);

    CommandList *const commands = begin();
    ASSERT_NE(commands, nullptr);
    commands->beginRendering(ColorTarget{});
    commands->bindPipeline(PipelineHandle{});
    commands->bindPipeline(stalePipeline);
    commands->bindVertexBuffer(0, BufferHandle{});
    commands->bindVertexBuffer(0, staleBuffer);
    commands->endRendering();
    ASSERT_TRUE(device.endFrame().has_value());

    EXPECT_EQ(device.frames()[0].size(), 3u); // beginRendering (with its barrier) and endRendering
    ASSERT_EQ(messages.size(), 4u);
    EXPECT_NE(messages[0].text.find("pipeline"), std::string::npos);
    EXPECT_NE(messages[1].text.find("pipeline"), std::string::npos);
    EXPECT_NE(messages[2].text.find("buffer"), std::string::npos);
    EXPECT_NE(messages[3].text.find("buffer"), std::string::npos);
    for (const Message &message : messages)
    {
        EXPECT_EQ(message.severity, Severity::Error);
    }
}

TEST_F(FakeDeviceTest, BindVertexBufferWithoutVertexUsageIsSkippedWithAnError)
{
    attach();
    const BufferHandle uniformOnly = makeBuffer(64, BufferUsage::Uniform);
    CommandList *const commands = begin();
    ASSERT_NE(commands, nullptr);
    commands->beginRendering(ColorTarget{});
    commands->bindVertexBuffer(0, uniformOnly);
    commands->endRendering();
    ASSERT_TRUE(device.endFrame().has_value());

    EXPECT_EQ(device.frames()[0].size(), 3u); // beginRendering (with its barrier) and endRendering
    ASSERT_EQ(messages.size(), 1u);
    EXPECT_EQ(messages[0].severity, Severity::Error);
    EXPECT_NE(messages[0].text.find("Vertex"), std::string::npos);
}

TEST_F(FakeDeviceTest, BindVertexBufferWithOffsetAtOrPastTheEndIsSkippedWithAnError)
{
    attach();
    const BufferHandle buffer = makeBuffer(64);
    CommandList *const commands = begin();
    ASSERT_NE(commands, nullptr);
    commands->beginRendering(ColorTarget{});
    commands->bindVertexBuffer(0, buffer, 64);
    commands->bindVertexBuffer(0, buffer, 1000);
    commands->bindVertexBuffer(0, buffer, 63);
    commands->endRendering();
    ASSERT_TRUE(device.endFrame().has_value());

    EXPECT_EQ(device.frames()[0].size(), 4u); // begin (with its barrier), the offset 63 bind, end
    EXPECT_EQ(errorCount(), 2u);
}

TEST_F(FakeDeviceTest, BindVertexBufferAtOrPastKMaxVertexBindingsIsSkippedWithAnError)
{
    attach();
    const BufferHandle buffer = makeBuffer();
    CommandList *const commands = begin();
    ASSERT_NE(commands, nullptr);
    commands->beginRendering(ColorTarget{});
    commands->bindVertexBuffer(kMaxVertexBindings, buffer);
    commands->bindVertexBuffer(kMaxVertexBindings - 1, buffer);
    commands->endRendering();
    ASSERT_TRUE(device.endFrame().has_value());

    EXPECT_EQ(device.frames()[0].size(), 4u); // begin (with its barrier), the binding 15 bind, end
    ASSERT_EQ(messages.size(), 1u);
    EXPECT_EQ(messages[0].severity, Severity::Error);
    EXPECT_NE(messages[0].text.find("kMaxVertexBindings"), std::string::npos);
}

TEST_F(FakeDeviceTest, CreatePipelineWithAVertexBindingAtKMaxVertexBindingsIsInvalidNamingBindings)
{
    GraphicsPipelineDescription description;
    description.vertex = {makeShader(), "main"};
    description.fragment = {makeShader(), "main"};
    description.bindings = {{kMaxVertexBindings, 12}};
    const auto pipeline = device.createPipeline(description);
    ASSERT_FALSE(pipeline.has_value());
    EXPECT_EQ(pipeline.error().code, ngen::ErrorCode::InvalidArgument);
    EXPECT_NE(pipeline.error().message.find("bindings"), std::string::npos) << pipeline.error().message;
}

TEST_F(FakeDeviceTest, DrawIndexedWithAnIndexBufferButNoPipelineIsSkippedWithAnError)
{
    attach();
    const BufferHandle indices = makeBuffer(64, BufferUsage::Index);
    CommandList *const commands = begin();
    ASSERT_NE(commands, nullptr);
    commands->beginRendering(ColorTarget{});
    commands->bindIndexBuffer(indices, IndexType::Uint16);
    commands->drawIndexed(6);
    commands->endRendering();
    ASSERT_TRUE(device.endFrame().has_value());

    for (const RecordedCommand &command : device.frames()[0])
    {
        EXPECT_FALSE(std::holds_alternative<DrawIndexedCommand>(command));
    }
    ASSERT_EQ(messages.size(), 1u);
    EXPECT_EQ(messages[0].text, "drawIndexed: no pipeline is bound");
}

TEST_F(FakeDeviceTest, DrawWithNoPipelineBoundInTheFrameIsSkippedWithAnError)
{
    attach();
    CommandList *const commands = begin();
    ASSERT_NE(commands, nullptr);
    commands->beginRendering(ColorTarget{});
    commands->draw(3);
    commands->endRendering();
    ASSERT_TRUE(device.endFrame().has_value());

    EXPECT_EQ(device.frames()[0].size(), 3u); // begin (with its barrier) and end
    ASSERT_EQ(messages.size(), 1u);
    EXPECT_EQ(messages[0].severity, Severity::Error);
    EXPECT_EQ(messages[0].text, "draw: no pipeline is bound");
}

TEST_F(FakeDeviceTest, DrawWithAVertexBindingThePipelineReadsUnboundIsSkippedWithAnErrorNamingIt)
{
    attach();
    GraphicsPipelineDescription description;
    description.vertex = {makeShader(), "main"};
    description.fragment = {makeShader(), "main"};
    description.bindings = {{0, 12}, {1, 8}};
    description.attributes = {{0, 0, Format::R32G32B32Float, 0}, {1, 1, Format::R32G32Float, 0}};
    const auto pipeline = device.createPipeline(description);
    ASSERT_TRUE(pipeline.has_value());
    const BufferHandle buffer = makeBuffer();
    CommandList *const commands = begin();
    ASSERT_NE(commands, nullptr);
    commands->beginRendering(ColorTarget{});
    commands->bindPipeline(*pipeline);
    commands->bindVertexBuffer(0, buffer);
    commands->draw(3);
    commands->endRendering();
    ASSERT_TRUE(device.endFrame().has_value());

    for (const RecordedCommand &command : device.frames()[0])
    {
        EXPECT_FALSE(std::holds_alternative<DrawCommand>(command));
    }
    ASSERT_EQ(messages.size(), 1u);
    EXPECT_EQ(messages[0].severity, Severity::Error);
    EXPECT_NE(messages[0].text.find("vertex binding 1"), std::string::npos) << messages[0].text;
}

TEST_F(FakeDeviceTest, AVertexBufferBoundInOnePassStillSatisfiesADrawInTheNextPassOfTheFrame)
{
    attach();
    const PipelineHandle pipeline = makePipeline();
    const BufferHandle buffer = makeBuffer();
    CommandList *const commands = begin();
    ASSERT_NE(commands, nullptr);
    commands->beginRendering(ColorTarget{});
    commands->bindPipeline(pipeline);
    commands->bindVertexBuffer(0, buffer);
    commands->endRendering();
    commands->beginRendering(ColorTarget{LoadOp::Load, StoreOp::Store});
    commands->bindPipeline(pipeline);
    commands->draw(3);
    commands->endRendering();
    ASSERT_TRUE(device.endFrame().has_value());

    const std::vector<RecordedCommand> &frame = device.frames()[0];
    EXPECT_EQ(std::ranges::count_if(frame, [](const RecordedCommand &c) { return std::holds_alternative<DrawCommand>(c); }),
              1);
    EXPECT_TRUE(messages.empty());
}

// Index buffers

TEST_F(FakeDeviceTest, IndexedDrawRecordsEachCommandWithItsArguments)
{
    attach();
    const PipelineHandle pipeline = makePipeline();
    const BufferHandle vertices = makeBuffer();
    const BufferHandle indices = makeBuffer(64, BufferUsage::Index);
    CommandList *const commands = begin();
    ASSERT_NE(commands, nullptr);
    commands->beginRendering(ColorTarget{});
    commands->bindPipeline(pipeline);
    commands->bindVertexBuffer(0, vertices);
    commands->bindIndexBuffer(indices, IndexType::Uint16);
    commands->drawIndexed(6);
    commands->bindIndexBuffer(indices, IndexType::Uint32, 8);
    commands->drawIndexed(3, 2, 1, -4, 5);
    commands->endRendering();
    ASSERT_TRUE(device.endFrame().has_value());

    const std::vector<RecordedCommand> expected{
        Barrier{SwapChainImage{}, ResourceState::Undefined, ResourceState::ColorAttachment},
        BeginRenderingCommand{ColorTarget{}},
        BindPipelineCommand{pipeline},
        BindVertexBufferCommand{0, vertices, 0},
        BindIndexBufferCommand{indices, IndexType::Uint16, 0},
        DrawIndexedCommand{6, 1, 0, 0, 0},
        BindIndexBufferCommand{indices, IndexType::Uint32, 8},
        DrawIndexedCommand{3, 2, 1, -4, 5},
        EndRenderingCommand{},
    };
    EXPECT_EQ(device.frames()[0], expected);
    EXPECT_TRUE(messages.empty());
}

TEST_F(FakeDeviceTest, DrawIndexedWithNoIndexBufferInThePassRecordsNothingAndSendsOneError)
{
    attach();
    const PipelineHandle pipeline = makePipeline();
    const BufferHandle vertices = makeBuffer();
    const BufferHandle indices = makeBuffer(64, BufferUsage::Index);
    CommandList *const commands = begin();
    ASSERT_NE(commands, nullptr);
    commands->beginRendering(ColorTarget{});
    commands->bindIndexBuffer(indices, IndexType::Uint16);
    commands->endRendering();
    // The index buffer was bound in the previous pass: each beginRendering clears it.
    commands->beginRendering(ColorTarget{});
    commands->bindPipeline(pipeline);
    commands->bindVertexBuffer(0, vertices);
    commands->drawIndexed(6);
    commands->endRendering();
    ASSERT_TRUE(device.endFrame().has_value());

    for (const RecordedCommand &command : device.frames()[0])
    {
        EXPECT_FALSE(std::holds_alternative<DrawIndexedCommand>(command));
    }
    ASSERT_EQ(messages.size(), 1u);
    EXPECT_EQ(messages[0].severity, Severity::Error);
    EXPECT_NE(messages[0].text.find("drawIndexed"), std::string::npos);
}

TEST_F(FakeDeviceTest, BindPipelineKeepsTheIndexBufferBound)
{
    attach();
    const PipelineHandle pipeline = makePipeline();
    const BufferHandle vertices = makeBuffer();
    const BufferHandle indices = makeBuffer(64, BufferUsage::Index);
    CommandList *const commands = begin();
    ASSERT_NE(commands, nullptr);
    commands->beginRendering(ColorTarget{});
    commands->bindIndexBuffer(indices, IndexType::Uint16);
    commands->bindPipeline(pipeline);
    commands->bindVertexBuffer(0, vertices);
    commands->drawIndexed(6);
    commands->endRendering();
    ASSERT_TRUE(device.endFrame().has_value());

    EXPECT_EQ(device.frames()[0].back(), RecordedCommand{EndRenderingCommand{}});
    EXPECT_TRUE(std::holds_alternative<DrawIndexedCommand>(device.frames()[0][device.frames()[0].size() - 2]));
    EXPECT_TRUE(messages.empty());
}

TEST_F(FakeDeviceTest, BindIndexBufferWithOffsetNotAMultipleOfTheIndexSizeIsSkippedWithAnError)
{
    attach();
    const BufferHandle indices = makeBuffer(64, BufferUsage::Index);
    CommandList *const commands = begin();
    ASSERT_NE(commands, nullptr);
    commands->beginRendering(ColorTarget{});
    commands->bindIndexBuffer(indices, IndexType::Uint32, 2);
    commands->bindIndexBuffer(indices, IndexType::Uint16, 1);
    commands->bindIndexBuffer(indices, IndexType::Uint16, 2);
    commands->bindIndexBuffer(indices, IndexType::Uint32, 4);
    commands->endRendering();
    ASSERT_TRUE(device.endFrame().has_value());

    EXPECT_EQ(device.frames()[0].size(), 5u); // barrier, begin, the two valid binds, end
    EXPECT_EQ(errorCount(), 2u);
    EXPECT_EQ(messages.size(), 2u);
}

TEST_F(FakeDeviceTest, BindIndexBufferWithOffsetAtOrPastTheEndIsSkippedWithAnError)
{
    attach();
    const BufferHandle indices = makeBuffer(64, BufferUsage::Index);
    CommandList *const commands = begin();
    ASSERT_NE(commands, nullptr);
    commands->beginRendering(ColorTarget{});
    commands->bindIndexBuffer(indices, IndexType::Uint16, 64);
    commands->bindIndexBuffer(indices, IndexType::Uint16, 1000);
    commands->endRendering();
    ASSERT_TRUE(device.endFrame().has_value());

    EXPECT_EQ(device.frames()[0].size(), 3u);
    EXPECT_EQ(errorCount(), 2u);
}

TEST_F(FakeDeviceTest, BindIndexBufferWithoutIndexUsageIsSkippedWithAnErrorNamingTheUsage)
{
    attach();
    const BufferHandle vertexOnly = makeBuffer(64, BufferUsage::Vertex);
    CommandList *const commands = begin();
    ASSERT_NE(commands, nullptr);
    commands->beginRendering(ColorTarget{});
    commands->bindIndexBuffer(vertexOnly, IndexType::Uint16);
    commands->endRendering();
    ASSERT_TRUE(device.endFrame().has_value());

    EXPECT_EQ(device.frames()[0].size(), 3u);
    ASSERT_EQ(messages.size(), 1u);
    EXPECT_EQ(messages[0].severity, Severity::Error);
    EXPECT_NE(messages[0].text.find("BufferUsage::Index"), std::string::npos);
}

TEST_F(FakeDeviceTest, IndexedCommandsOutsideRenderingOrWithAStaleBufferAreSkippedWithAnError)
{
    attach();
    const BufferHandle indices = makeBuffer(64, BufferUsage::Index);
    const BufferHandle stale = makeBuffer(64, BufferUsage::Index);
    device.destroy(stale);
    CommandList *const commands = begin();
    ASSERT_NE(commands, nullptr);
    commands->bindIndexBuffer(indices, IndexType::Uint16);
    commands->drawIndexed(6);
    commands->beginRendering(ColorTarget{});
    commands->bindIndexBuffer(stale, IndexType::Uint16);
    commands->bindIndexBuffer(BufferHandle{}, IndexType::Uint16);
    commands->endRendering();
    ASSERT_TRUE(device.endFrame().has_value());

    EXPECT_EQ(device.frames()[0].size(), 3u);
    EXPECT_EQ(errorCount(), 4u);
}

TEST_F(FakeDeviceTest, DrawIndexedIsCheckedAsDrawIsForBindGroupsAndPushConstants)
{
    attach();
    GraphicsPipelineDescription description;
    description.vertex = {makeShader(), "main"};
    description.fragment = {makeShader(), "main"};
    description.bindings = {{0, 12}};
    description.attributes = {{0, 0, Format::R32G32B32Float, 0}};
    description.pushConstantSize = 4;
    const auto pipeline = device.createPipeline(description);
    ASSERT_TRUE(pipeline.has_value());
    const BufferHandle indices = makeBuffer(64, BufferUsage::Index);
    CommandList *const commands = begin();
    ASSERT_NE(commands, nullptr);
    commands->beginRendering(ColorTarget{});
    commands->bindPipeline(*pipeline);
    commands->bindVertexBuffer(0, makeBuffer());
    commands->bindIndexBuffer(indices, IndexType::Uint16);
    commands->drawIndexed(6);
    commands->endRendering();
    ASSERT_TRUE(device.endFrame().has_value());

    for (const RecordedCommand &command : device.frames()[0])
    {
        EXPECT_FALSE(std::holds_alternative<DrawIndexedCommand>(command));
    }
    ASSERT_EQ(messages.size(), 1u);
    EXPECT_NE(messages[0].text.find("drawIndexed"), std::string::npos);
    EXPECT_NE(messages[0].text.find("push constants"), std::string::npos);
}

TEST_F(FakeDeviceTest, CommandsAfterEndFrameAreSkippedWithAnError)
{
    attach();
    const PipelineHandle pipeline = makePipeline();
    const BufferHandle buffer = makeBuffer();
    CommandList *const commands = begin();
    ASSERT_NE(commands, nullptr);
    ASSERT_TRUE(device.endFrame().has_value());

    commands->beginRendering(ColorTarget{});
    commands->setViewport(0, 0, 1, 1);
    commands->setScissor(0, 0, 1, 1);
    commands->draw(3);
    commands->endRendering();

    EXPECT_EQ(errorCount(), 5u);
    EXPECT_NE(messages[0].text.find("after endFrame"), std::string::npos);
    EXPECT_TRUE(device.frames()[0].empty());

    // The next frame records again.
    CommandList *const next = begin();
    ASSERT_NE(next, nullptr);
    next->beginRendering(ColorTarget{});
    next->bindPipeline(pipeline);
    next->bindVertexBuffer(0, buffer);
    next->draw(1);
    next->endRendering();
    ASSERT_TRUE(device.endFrame().has_value());
    EXPECT_EQ(errorCount(), 5u);
    EXPECT_EQ(device.frames()[1].size(), 6u); // begin (with its barrier), pipeline, buffer, draw, end
}

// Barriers

namespace
{
    Barrier swapChainBarrier(const ResourceState before, const ResourceState after)
    {
        return Barrier{SwapChainImage{}, before, after};
    }
} // namespace

TEST_F(FakeDeviceTest, TwoPassesWithExplicitBarriersRecordBothBarriersAndNoOther)
{
    attach();
    CommandList *const commands = begin();
    ASSERT_NE(commands, nullptr);
    commands->barrier(swapChainBarrier(ResourceState::Undefined, ResourceState::ColorAttachment));
    commands->beginRendering(ColorTarget{});
    commands->endRendering();
    commands->barrier(swapChainBarrier(ResourceState::ColorAttachment, ResourceState::ColorAttachment));
    commands->beginRendering(ColorTarget{LoadOp::Load, StoreOp::Store});
    commands->endRendering();
    ASSERT_TRUE(device.endFrame().has_value());

    const std::vector<RecordedCommand> expected{
        swapChainBarrier(ResourceState::Undefined, ResourceState::ColorAttachment),
        BeginRenderingCommand{ColorTarget{}},
        EndRenderingCommand{},
        swapChainBarrier(ResourceState::ColorAttachment, ResourceState::ColorAttachment),
        BeginRenderingCommand{ColorTarget{LoadOp::Load, StoreOp::Store}},
        EndRenderingCommand{},
    };
    EXPECT_EQ(device.frames()[0], expected);
    EXPECT_TRUE(messages.empty());
}

TEST_F(FakeDeviceTest, BarrierFromTheWrongStateRecordsNothingAndNamesBothStates)
{
    attach();
    CommandList *const commands = begin();
    ASSERT_NE(commands, nullptr);
    commands->barrier(swapChainBarrier(ResourceState::ColorAttachment, ResourceState::Present));
    ASSERT_TRUE(device.endFrame().has_value());

    EXPECT_TRUE(device.frames()[0].empty());
    ASSERT_EQ(messages.size(), 1u);
    EXPECT_EQ(messages[0].severity, Severity::Error);
    EXPECT_NE(messages[0].text.find("Undefined"), std::string::npos) << messages[0].text;
    EXPECT_NE(messages[0].text.find("ColorAttachment"), std::string::npos) << messages[0].text;
}

TEST_F(FakeDeviceTest, BarrierInsideRenderingRecordsNothingAndSendsOneError)
{
    attach();
    CommandList *const commands = begin();
    ASSERT_NE(commands, nullptr);
    commands->beginRendering(ColorTarget{});
    commands->barrier(swapChainBarrier(ResourceState::ColorAttachment, ResourceState::ColorAttachment));
    commands->endRendering();
    ASSERT_TRUE(device.endFrame().has_value());

    const std::vector<RecordedCommand> expected{
        swapChainBarrier(ResourceState::Undefined, ResourceState::ColorAttachment),
        BeginRenderingCommand{ColorTarget{}},
        EndRenderingCommand{},
    };
    EXPECT_EQ(device.frames()[0], expected);
    ASSERT_EQ(messages.size(), 1u);
    EXPECT_EQ(messages[0].severity, Severity::Error);
}

TEST_F(FakeDeviceTest, BarrierToUndefinedIsSkippedWithAnError)
{
    attach();
    CommandList *const commands = begin();
    ASSERT_NE(commands, nullptr);
    commands->barrier(swapChainBarrier(ResourceState::Undefined, ResourceState::Undefined));
    commands->barrier(swapChainBarrier(ResourceState::Undefined, ResourceState::ColorAttachment));
    commands->barrier(swapChainBarrier(ResourceState::ColorAttachment, ResourceState::Undefined));
    ASSERT_TRUE(device.endFrame().has_value());

    const std::vector<RecordedCommand> expected{
        swapChainBarrier(ResourceState::Undefined, ResourceState::ColorAttachment),
    };
    EXPECT_EQ(device.frames()[0], expected);
    ASSERT_EQ(messages.size(), 2u);
    for (const Message &message : messages)
    {
        EXPECT_EQ(message.severity, Severity::Error);
        EXPECT_NE(message.text.find("Undefined"), std::string::npos) << message.text;
    }
}

TEST_F(FakeDeviceTest, BarrierMovingTheSwapChainImageToOrFromShaderReadIsSkippedWithAnError)
{
    attach();
    CommandList *const commands = begin();
    ASSERT_NE(commands, nullptr);
    commands->barrier(swapChainBarrier(ResourceState::Undefined, ResourceState::ShaderRead));
    commands->barrier(swapChainBarrier(ResourceState::ShaderRead, ResourceState::ColorAttachment));
    ASSERT_TRUE(device.endFrame().has_value());

    EXPECT_TRUE(device.frames()[0].empty());
    ASSERT_EQ(messages.size(), 2u);
    for (const Message &message : messages)
    {
        EXPECT_EQ(message.severity, Severity::Error);
        EXPECT_NE(message.text.find("ShaderRead"), std::string::npos) << message.text;
    }
}

TEST_F(FakeDeviceTest, BarrierOnATestImageRecordsNothingAndSendsOneErrorNamingIt)
{
    attach();
    CommandList *const commands = begin();
    ASSERT_NE(commands, nullptr);
    commands->barrier(Barrier{TestImage{1}, ResourceState::Undefined, ResourceState::ShaderRead});
    // The swap chain image's tracked state is untouched by the rejected barrier.
    commands->barrier(swapChainBarrier(ResourceState::Undefined, ResourceState::ColorAttachment));
    ASSERT_TRUE(device.endFrame().has_value());

    ASSERT_EQ(messages.size(), 1u);
    EXPECT_EQ(messages[0].severity, Severity::Error);
    EXPECT_NE(messages[0].text.find("TestImage"), std::string::npos) << messages[0].text;
    EXPECT_EQ(device.frames()[0],
              (std::vector<RecordedCommand>{swapChainBarrier(ResourceState::Undefined, ResourceState::ColorAttachment)}));
}

TEST_F(FakeDeviceTest, EachBarrierLeavesTheImageInItsAfterState)
{
    attach();
    CommandList *const commands = begin();
    ASSERT_NE(commands, nullptr);
    commands->barrier(swapChainBarrier(ResourceState::Undefined, ResourceState::Present));
    commands->barrier(swapChainBarrier(ResourceState::Present, ResourceState::ColorAttachment));
    commands->barrier(swapChainBarrier(ResourceState::ColorAttachment, ResourceState::Present));
    ASSERT_TRUE(device.endFrame().has_value());

    // endFrame's transition to Present is not recorded.
    const std::vector<RecordedCommand> expected{
        swapChainBarrier(ResourceState::Undefined, ResourceState::Present),
        swapChainBarrier(ResourceState::Present, ResourceState::ColorAttachment),
        swapChainBarrier(ResourceState::ColorAttachment, ResourceState::Present),
    };
    EXPECT_EQ(device.frames()[0], expected);
    EXPECT_TRUE(messages.empty());
}

TEST_F(FakeDeviceTest, BeginRenderingMovesTheImageFromItsTrackedStateOnlyWhenNotAColorAttachment)
{
    attach();
    CommandList *const commands = begin();
    ASSERT_NE(commands, nullptr);
    commands->barrier(swapChainBarrier(ResourceState::Undefined, ResourceState::Present));
    commands->beginRendering(ColorTarget{});
    commands->endRendering();
    commands->beginRendering(ColorTarget{}); // already a ColorAttachment: no barrier
    commands->endRendering();
    ASSERT_TRUE(device.endFrame().has_value());

    const std::vector<RecordedCommand> expected{
        swapChainBarrier(ResourceState::Undefined, ResourceState::Present),
        swapChainBarrier(ResourceState::Present, ResourceState::ColorAttachment),
        BeginRenderingCommand{ColorTarget{}},
        EndRenderingCommand{},
        BeginRenderingCommand{ColorTarget{}},
        EndRenderingCommand{},
    };
    EXPECT_EQ(device.frames()[0], expected);
    EXPECT_TRUE(messages.empty());
}

TEST_F(FakeDeviceTest, TheImageIsUndefinedAtEveryBeginFrame)
{
    attach();
    for (int frame = 0; frame < 3; ++frame)
    {
        CommandList *const commands = begin();
        ASSERT_NE(commands, nullptr);
        // The frame before left the image a ColorAttachment (and endFrame made it Present).
        commands->barrier(swapChainBarrier(ResourceState::Undefined, ResourceState::ColorAttachment));
        commands->beginRendering(ColorTarget{});
        commands->endRendering();
        ASSERT_TRUE(device.endFrame().has_value());
        device.completeFrames();
    }

    const std::vector<RecordedCommand> expected{
        swapChainBarrier(ResourceState::Undefined, ResourceState::ColorAttachment),
        BeginRenderingCommand{ColorTarget{}},
        EndRenderingCommand{},
    };
    ASSERT_EQ(device.frames().size(), 3u);
    for (const std::vector<RecordedCommand> &frame : device.frames())
    {
        EXPECT_EQ(frame, expected);
    }
    EXPECT_TRUE(messages.empty());
}

// Depth targets

namespace
{
    Barrier depthBarrier(const ResourceState before, const ResourceState after)
    {
        return Barrier{SwapChainDepth{}, before, after};
    }
} // namespace

TEST_F(FakeDeviceTest, DepthFormatIsD32Float)
{
    EXPECT_EQ(device.depthFormat(), DepthFormat::D32Float);
}

TEST(FakeDevice, SampleCountIsTheDescriptionsAsGivenAnd1ByDefault)
{
    EXPECT_EQ(FakeDevice().sampleCount(), 1u);
    DeviceDescription description;
    description.sampleCount = 4;
    EXPECT_EQ(FakeDevice(description).sampleCount(), 4u);
    // As given: the fake neither rejects a count nor lowers it to one a GPU supports.
    description.sampleCount = 3;
    EXPECT_EQ(FakeDevice(description).sampleCount(), 3u);
}

TEST(FakeDevice, PipelineCacheDataIsTheDescriptionsAsGivenWithNoMessage)
{
    size_t messages = 0;
    DeviceDescription description;
    description.messageSink = [&messages](Severity, std::string_view) { ++messages; };
    EXPECT_EQ(FakeDevice(description).pipelineCacheData().value(), std::vector<std::byte>{});

    // As given: the fake does not check that a device could use the bytes.
    description.pipelineCache = {std::byte{1}, std::byte{2}, std::byte{3}};
    EXPECT_EQ(FakeDevice(description).pipelineCacheData().value(), description.pipelineCache);
    EXPECT_EQ(messages, 0u);
}

TEST_F(FakeDeviceTest, BeginRenderingWithDepthRecordsTheColorBarrierThenTheDepthBarrierThenTheCommand)
{
    attach();
    CommandList *const commands = begin();
    ASSERT_NE(commands, nullptr);
    const DepthTarget depth;
    commands->beginRendering(ColorTarget{}, &depth);
    commands->endRendering();
    ASSERT_TRUE(device.endFrame().has_value());

    const std::vector<RecordedCommand> expected{
        Barrier{SwapChainImage{}, ResourceState::Undefined, ResourceState::ColorAttachment},
        Barrier{SwapChainDepth{}, ResourceState::Undefined, ResourceState::DepthAttachment},
        BeginRenderingCommand{ColorTarget{}, DepthTarget{}},
        EndRenderingCommand{},
    };
    EXPECT_EQ(device.frames()[0], expected);
    EXPECT_TRUE(messages.empty());
}

TEST_F(FakeDeviceTest, BeginRenderingWithoutDepthRecordsNoDepthBarrierAndNoDepthTarget)
{
    attach();
    CommandList *const commands = begin();
    ASSERT_NE(commands, nullptr);
    commands->beginRendering(ColorTarget{});
    commands->endRendering();
    ASSERT_TRUE(device.endFrame().has_value());

    const auto *const begun = std::get_if<BeginRenderingCommand>(&device.frames()[0][1]);
    ASSERT_NE(begun, nullptr);
    EXPECT_FALSE(begun->depth.has_value());
    EXPECT_EQ(device.frames()[0].size(), 3u);
    EXPECT_TRUE(messages.empty());
}

TEST_F(FakeDeviceTest, ASecondPassWithDepthInTheSameFrameRecordsNoDepthBarrier)
{
    attach();
    CommandList *const commands = begin();
    ASSERT_NE(commands, nullptr);
    const DepthTarget depth{LoadOp::Load, StoreOp::Store, 0.5f};
    commands->beginRendering(ColorTarget{}, &depth);
    commands->endRendering();
    commands->beginRendering(ColorTarget{}, &depth);
    commands->endRendering();
    ASSERT_TRUE(device.endFrame().has_value());

    const std::vector<RecordedCommand> expected{
        Barrier{SwapChainImage{}, ResourceState::Undefined, ResourceState::ColorAttachment},
        Barrier{SwapChainDepth{}, ResourceState::Undefined, ResourceState::DepthAttachment},
        BeginRenderingCommand{ColorTarget{}, depth},
        EndRenderingCommand{},
        BeginRenderingCommand{ColorTarget{}, depth},
        EndRenderingCommand{},
    };
    EXPECT_EQ(device.frames()[0], expected);
    EXPECT_TRUE(messages.empty());
}

TEST_F(FakeDeviceTest, ThePassWithoutDepthBetweenTwoWithDepthLeavesTheDepthImageAttached)
{
    attach();
    CommandList *const commands = begin();
    ASSERT_NE(commands, nullptr);
    const DepthTarget depth;
    commands->beginRendering(ColorTarget{}, &depth);
    commands->endRendering();
    commands->beginRendering(ColorTarget{});
    commands->endRendering();
    commands->beginRendering(ColorTarget{}, &depth);
    commands->endRendering();
    ASSERT_TRUE(device.endFrame().has_value());

    size_t depthBarriers = 0;
    for (const RecordedCommand &command : device.frames()[0])
    {
        const auto *const barrier = std::get_if<Barrier>(&command);
        depthBarriers += barrier != nullptr && barrier->target == BarrierTarget{SwapChainDepth{}} ? 1 : 0;
    }
    EXPECT_EQ(depthBarriers, 1u);
}

TEST_F(FakeDeviceTest, TheDepthImageIsUndefinedAtEveryBeginFrameAndEndFrameLeavesItAlone)
{
    attach();
    for (int frame = 0; frame < 2; ++frame)
    {
        CommandList *const commands = begin();
        ASSERT_NE(commands, nullptr);
        const DepthTarget depth;
        commands->beginRendering(ColorTarget{}, &depth);
        commands->endRendering();
        ASSERT_TRUE(device.endFrame().has_value());
        device.completeFrames();
    }

    ASSERT_EQ(device.frames().size(), 2u);
    EXPECT_EQ(device.frames()[0], device.frames()[1]);
    // endFrame recorded nothing for the depth image (no move to any other state).
    EXPECT_EQ(device.frames()[0].size(), 4u);
    EXPECT_TRUE(messages.empty());
}

TEST_F(FakeDeviceTest, ExplicitDepthBarriersAreRecordedAndTrackTheDepthImage)
{
    attach();
    CommandList *const commands = begin();
    ASSERT_NE(commands, nullptr);
    commands->barrier(depthBarrier(ResourceState::Undefined, ResourceState::DepthAttachment));
    const DepthTarget depth;
    commands->beginRendering(ColorTarget{}, &depth); // the depth image is already DepthAttachment: no second barrier
    commands->endRendering();
    // before is checked against the tracked state, DepthAttachment.
    commands->barrier(depthBarrier(ResourceState::Undefined, ResourceState::DepthAttachment));
    ASSERT_TRUE(device.endFrame().has_value());

    const std::vector<RecordedCommand> expected{
        depthBarrier(ResourceState::Undefined, ResourceState::DepthAttachment),
        Barrier{SwapChainImage{}, ResourceState::Undefined, ResourceState::ColorAttachment},
        BeginRenderingCommand{ColorTarget{}, depth},
        EndRenderingCommand{},
    };
    EXPECT_EQ(device.frames()[0], expected);
    ASSERT_EQ(messages.size(), 1u);
    EXPECT_EQ(messages[0].severity, Severity::Error);
}

TEST_F(FakeDeviceTest, ABarrierToAStateTheTargetNeverTakesRecordsNothingAndSendsOneError)
{
    attach();
    CommandList *const commands = begin();
    ASSERT_NE(commands, nullptr);
    commands->barrier(depthBarrier(ResourceState::Undefined, ResourceState::ColorAttachment));
    ASSERT_EQ(messages.size(), 1u);
    commands->barrier(Barrier{SwapChainImage{}, ResourceState::Undefined, ResourceState::DepthAttachment});
    ASSERT_EQ(messages.size(), 2u);
    ASSERT_TRUE(device.endFrame().has_value());

    EXPECT_TRUE(device.frames()[0].empty());
    for (const Message &message : messages)
    {
        EXPECT_EQ(message.severity, Severity::Error);
    }
}

TEST_F(FakeDeviceTest, BeginRenderingWithAClearDepthThatIsNotFiniteOrOutsideZeroToOneRecordsNothingAndSendsOneError)
{
    attach();
    CommandList *const commands = begin();
    ASSERT_NE(commands, nullptr);
    size_t expectedErrors = 0;
    for (const float bad : {std::numeric_limits<float>::quiet_NaN(), std::numeric_limits<float>::infinity(), -0.5f,
                            1.5f})
    {
        const DepthTarget depth{LoadOp::Clear, StoreOp::Store, bad};
        commands->beginRendering(ColorTarget{}, &depth);
        EXPECT_EQ(errorCount(), ++expectedErrors);
    }
    // The failed calls moved neither image and left no pass open, so a good one records both barriers.
    const DepthTarget good;
    commands->beginRendering(ColorTarget{}, &good);
    commands->endRendering();
    ASSERT_TRUE(device.endFrame().has_value());

    const std::vector<RecordedCommand> expected{
        Barrier{SwapChainImage{}, ResourceState::Undefined, ResourceState::ColorAttachment},
        Barrier{SwapChainDepth{}, ResourceState::Undefined, ResourceState::DepthAttachment},
        BeginRenderingCommand{ColorTarget{}, good},
        EndRenderingCommand{},
    };
    EXPECT_EQ(device.frames()[0], expected);
    EXPECT_EQ(errorCount(), expectedErrors);
}

TEST_F(FakeDeviceTest, CreatePipelineWithDepthWriteButNoDepthTestIsInvalidArgument)
{
    GraphicsPipelineDescription description;
    description.vertex = {makeShader(), "main"};
    description.fragment = {makeShader(), "main"};
    description.depth = DepthState{false, true};
    const auto result = device.createPipeline(description);
    ASSERT_FALSE(result.has_value());
    EXPECT_EQ(result.error().code, ngen::ErrorCode::InvalidArgument);
    EXPECT_EQ(device.livePipelines(), 0u);
}

TEST_F(FakeDeviceTest, ADepthPipelineBoundInAPassWithoutDepthRecordsNothingAndSendsOneErrorAndDrawsAreSkipped)
{
    attach();
    const PipelineHandle depthPipeline = makeDepthPipeline(DepthState{true, true});
    const BufferHandle vertices = makeBuffer();
    CommandList *const commands = begin();
    ASSERT_NE(commands, nullptr);
    commands->beginRendering(ColorTarget{});
    commands->bindVertexBuffer(0, vertices);
    commands->bindPipeline(depthPipeline);
    EXPECT_EQ(errorCount(), 1u);
    EXPECT_NE(messages[0].text.find("uses depth"), std::string::npos) << messages[0].text;
    commands->draw(3);
    commands->endRendering();
    ASSERT_TRUE(device.endFrame().has_value());

    for (const RecordedCommand &command : device.frames()[0])
    {
        EXPECT_FALSE(std::holds_alternative<BindPipelineCommand>(command));
        EXPECT_FALSE(std::holds_alternative<DrawCommand>(command));
    }
}

TEST_F(FakeDeviceTest, ADepthlessPipelineBoundInAPassWithDepthRecordsNothingAndSendsOneErrorAndDrawsAreSkipped)
{
    attach();
    const PipelineHandle plain = makePipeline();
    const BufferHandle vertices = makeBuffer();
    CommandList *const commands = begin();
    ASSERT_NE(commands, nullptr);
    const DepthTarget depth;
    commands->beginRendering(ColorTarget{}, &depth);
    commands->bindVertexBuffer(0, vertices);
    commands->bindPipeline(plain);
    EXPECT_EQ(errorCount(), 1u);
    EXPECT_NE(messages[0].text.find("does not use depth"), std::string::npos) << messages[0].text;
    commands->draw(3);
    commands->endRendering();
    ASSERT_TRUE(device.endFrame().has_value());

    for (const RecordedCommand &command : device.frames()[0])
    {
        EXPECT_FALSE(std::holds_alternative<BindPipelineCommand>(command));
        EXPECT_FALSE(std::holds_alternative<DrawCommand>(command));
    }
}

TEST_F(FakeDeviceTest, APipelineNotMadeForTheSwapChainRecordsNothingAndSendsOneErrorAndDrawsAreSkipped)
{
    GraphicsPipelineDescription description;
    description.vertex = {makeShader(), "main"};
    description.fragment = {makeShader(), "main"};
    for (const uint32_t samples : {1u, 2u, 4u, 8u})
    {
        description.targets = {TextureTarget{TextureFormat::R16G16B16A16Float, samples}};
        EXPECT_TRUE(device.createPipeline(description).has_value()) << samples;
    }
    const auto pipeline = device.createPipeline(description);
    ASSERT_TRUE(pipeline.has_value());

    attach();
    CommandList *const commands = begin();
    ASSERT_NE(commands, nullptr);
    commands->beginRendering(ColorTarget{});
    commands->bindPipeline(*pipeline);
    ASSERT_EQ(errorCount(), 1u);
    EXPECT_NE(messages.back().text.find("SwapChainTarget"), std::string::npos) << messages.back().text;
    commands->draw(3);
    EXPECT_EQ(errorCount(), 2u);
    commands->endRendering();
    ASSERT_TRUE(device.endFrame().has_value());
    // The image's barrier, beginRendering and endRendering.
    ASSERT_EQ(device.frames().size(), 1u);
    EXPECT_EQ(device.frames()[0].size(), 3u);
}

TEST_F(FakeDeviceTest, ADrawAfterARefusedPipelineIsSkippedEvenWhenAMatchingPipelineWasBoundBefore)
{
    attach();
    const PipelineHandle plain = makePipeline();
    const PipelineHandle depthPipeline = makeDepthPipeline(DepthState{true, true});
    const BufferHandle vertices = makeBuffer();
    CommandList *const commands = begin();
    ASSERT_NE(commands, nullptr);
    commands->beginRendering(ColorTarget{});
    commands->bindVertexBuffer(0, vertices);
    commands->bindPipeline(plain);
    commands->draw(3);
    commands->bindPipeline(depthPipeline); // refused
    commands->draw(3);                     // skipped: the refused pipeline replaced the matching one
    commands->bindPipeline(plain);         // a matching pipeline again
    commands->draw(3);
    commands->endRendering();
    ASSERT_TRUE(device.endFrame().has_value());

    size_t draws = 0;
    for (const RecordedCommand &command : device.frames()[0])
    {
        draws += std::holds_alternative<DrawCommand>(command) ? 1 : 0;
    }
    EXPECT_EQ(draws, 2u);
    EXPECT_EQ(errorCount(), 2u); // the refused bind, and the draw after it
}

TEST_F(FakeDeviceTest, ADrawInALaterPassIsSkippedWhileTheLastPipelineBoundWasRefused)
{
    attach();
    const PipelineHandle depthPipeline = makeDepthPipeline(DepthState{true, true});
    const BufferHandle vertices = makeBuffer();
    CommandList *const commands = begin();
    ASSERT_NE(commands, nullptr);
    commands->beginRendering(ColorTarget{});
    commands->bindPipeline(depthPipeline); // refused: this pass has no depth
    EXPECT_EQ(errorCount(), 1u);
    commands->endRendering();
    const DepthTarget depth;
    commands->beginRendering(ColorTarget{}, &depth); // the refused pipeline would match this pass
    commands->bindVertexBuffer(0, vertices);
    commands->draw(3);
    EXPECT_EQ(errorCount(), 2u);
    commands->endRendering();
    ASSERT_TRUE(device.endFrame().has_value());

    for (const RecordedCommand &command : device.frames()[0])
    {
        EXPECT_FALSE(std::holds_alternative<DrawCommand>(command));
    }
}

TEST_F(FakeDeviceTest, MatchingDepthPipelinesRecordAndDrawWithNoMessages)
{
    attach();
    const PipelineHandle depthPipeline = makeDepthPipeline(DepthState{true, true, CompareOp::Less});
    const BufferHandle vertices = makeBuffer();
    CommandList *const commands = begin();
    ASSERT_NE(commands, nullptr);
    const DepthTarget depth;
    commands->beginRendering(ColorTarget{}, &depth);
    commands->bindPipeline(depthPipeline);
    commands->bindVertexBuffer(0, vertices);
    commands->draw(3);
    commands->endRendering();
    ASSERT_TRUE(device.endFrame().has_value());

    EXPECT_TRUE(messages.empty());
    EXPECT_TRUE(std::holds_alternative<DrawCommand>(device.frames()[0][5]));
}

TEST_F(FakeDeviceTest, ADepthPipelineBoundInAnEarlierPassCannotDrawInAPassWithoutDepth)
{
    attach();
    const PipelineHandle depthPipeline = makeDepthPipeline(DepthState{true, false});
    const BufferHandle vertices = makeBuffer();
    CommandList *const commands = begin();
    ASSERT_NE(commands, nullptr);
    const DepthTarget depth;
    commands->beginRendering(ColorTarget{}, &depth);
    commands->bindPipeline(depthPipeline);
    commands->bindVertexBuffer(0, vertices);
    commands->endRendering();
    commands->beginRendering(ColorTarget{}); // the frame's pipeline stays bound, but this pass has no depth
    commands->draw(3);
    commands->endRendering();
    ASSERT_TRUE(device.endFrame().has_value());

    EXPECT_EQ(errorCount(), 1u);
    for (const RecordedCommand &command : device.frames()[0])
    {
        EXPECT_FALSE(std::holds_alternative<DrawCommand>(command));
    }
}

TEST_F(FakeDeviceTest, BarrierAfterEndFrameIsSkippedWithAnError)
{
    attach();
    CommandList *const commands = begin();
    ASSERT_NE(commands, nullptr);
    ASSERT_TRUE(device.endFrame().has_value());

    commands->barrier(swapChainBarrier(ResourceState::Undefined, ResourceState::ColorAttachment));
    ASSERT_EQ(messages.size(), 1u);
    EXPECT_EQ(messages[0].severity, Severity::Error);
    EXPECT_NE(messages[0].text.find("after endFrame"), std::string::npos);
    EXPECT_TRUE(device.frames()[0].empty());
}

// Deferred destruction

TEST_F(FakeDeviceTest, BufferDestroyedDuringFrameIsFreedByNextBeginFrameAfterCompletion)
{
    attach();
    const BufferHandle buffer = makeBuffer();
    (void)begin();
    device.destroy(buffer);
    ASSERT_TRUE(device.endFrame().has_value());
    EXPECT_EQ(device.liveBuffers(), 1u);

    device.completeFrames();
    EXPECT_EQ(device.liveBuffers(), 1u); // freed by beginFrame, not by completion
    (void)begin();
    EXPECT_EQ(device.liveBuffers(), 0u);
}

TEST_F(FakeDeviceTest, DestroyedResourceOutlivesFramesStillExecutingAcrossBeginFrames)
{
    attach();
    const ShaderHandle shader = makeShader();
    (void)begin();
    device.destroy(shader);
    ASSERT_TRUE(device.endFrame().has_value());

    (void)begin(); // frame 2: frame 1 is still executing
    ASSERT_TRUE(device.endFrame().has_value());
    EXPECT_EQ(device.liveShaders(), 1u);

    (void)begin(); // frame 3: both slots are busy, so frame 1 finishes
    EXPECT_EQ(device.liveShaders(), 0u);
}

TEST_F(FakeDeviceTest, ResourceDestroyedAfterAFrameBeganOutlivesThatFrame)
{
    attach();
    const PipelineHandle pipeline = makePipeline();
    (void)begin();
    ASSERT_TRUE(device.endFrame().has_value());
    device.completeFrames();

    (void)begin(); // frame 2 begun, then the pipeline is destroyed
    device.destroy(pipeline);
    ASSERT_TRUE(device.endFrame().has_value());
    EXPECT_EQ(device.livePipelines(), 1u);
    (void)begin(); // frame 2 still executing
    EXPECT_EQ(device.livePipelines(), 1u);
    ASSERT_TRUE(device.endFrame().has_value());
    device.completeFrames();
    (void)begin();
    EXPECT_EQ(device.livePipelines(), 0u);
}

TEST_F(FakeDeviceTest, ResourceDestroyedWithNoFrameInFlightIsFreedByNextBeginFrame)
{
    attach();
    const BufferHandle buffer = makeBuffer();
    (void)begin();
    ASSERT_TRUE(device.endFrame().has_value());
    device.completeFrames();

    device.destroy(buffer);
    EXPECT_EQ(device.liveBuffers(), 1u);
    (void)begin();
    EXPECT_EQ(device.liveBuffers(), 0u);
}

TEST_F(FakeDeviceTest, ResourceDestroyedBeforeAnyFrameIsFreedByNextBeginFrame)
{
    attach();
    device.destroy(makeBuffer());
    (void)begin();
    EXPECT_EQ(device.liveBuffers(), 0u);
}

TEST_F(FakeDeviceTest, DestroyRetiresTheHandleAtOnceAndIgnoresNullAndStaleHandles)
{
    const BufferHandle buffer = makeBuffer();
    device.destroy(buffer);
    device.destroy(buffer);
    device.destroy(BufferHandle{});
    EXPECT_EQ(device.liveBuffers(), 1u); // retired once, still waiting

    const std::array<std::byte, 1> data{};
    EXPECT_FALSE(device.writeBuffer(buffer, 0, data).has_value());
}

TEST_F(FakeDeviceTest, WaitIdleFinishesSubmittedFrames)
{
    attach();
    const BufferHandle buffer = makeBuffer();
    (void)begin();
    device.destroy(buffer);
    ASSERT_TRUE(device.endFrame().has_value());
    device.waitIdle();
    (void)begin();
    EXPECT_EQ(device.liveBuffers(), 0u);
}

TEST(FakeDevice, DefaultSinkConstructsWithoutDescription)
{
    FakeDevice device;
    const auto frame = device.beginFrame();
    ASSERT_TRUE(frame.has_value());
    EXPECT_EQ(*frame, nullptr);
}

TEST(DefaultMessageSink, WritesWarningsAndErrorsToStderrAndDropsInfo)
{
    const MessageSink sink = makeDefaultMessageSink();

    ::testing::internal::CaptureStderr();
    sink(Severity::Info, "info text");
    EXPECT_EQ(::testing::internal::GetCapturedStderr(), "");

    ::testing::internal::CaptureStderr();
    sink(Severity::Warning, "warning text");
    sink(Severity::Error, "error text");
    const std::string output = ::testing::internal::GetCapturedStderr();
    EXPECT_NE(output.find("warning text"), std::string::npos);
    EXPECT_NE(output.find("error text"), std::string::npos);
}

TEST(FakeDevice, EmptyMessageSinkFallsBackToTheDefaultSink)
{
    DeviceDescription description;
    description.messageSink = MessageSink{};
    FakeDevice device{std::move(description)};
    ::testing::internal::CaptureStderr();
    const auto result = device.endFrame();
    const std::string output = ::testing::internal::GetCapturedStderr();
    EXPECT_FALSE(result.has_value());
    EXPECT_NE(output.find("endFrame"), std::string::npos);
}

// Injected frame failures

TEST_F(FakeDeviceTest, FailNextBeginFrameReturnsThatErrorOnceThenBeginsFrames)
{
    attach();
    device.failNextBeginFrame(ngen::makeError(ngen::ErrorCode::DeviceLost, "lost"));

    const auto failed = device.beginFrame();
    ASSERT_FALSE(failed.has_value());
    EXPECT_EQ(failed.error().code, ngen::ErrorCode::DeviceLost);
    EXPECT_EQ(failed.error().message, "lost");

    const auto next = device.beginFrame();
    ASSERT_TRUE(next.has_value());
    EXPECT_NE(*next, nullptr);
    EXPECT_TRUE(messages.empty());
}

TEST_F(FakeDeviceTest, FailedBeginFrameBeginsNoFrame)
{
    attach();
    device.failNextBeginFrame(ngen::makeError(ngen::ErrorCode::DeviceLost, "lost"));
    ASSERT_FALSE(device.beginFrame().has_value());

    // No frame is open: endFrame is misuse, and a later beginFrame is not "already recording".
    EXPECT_FALSE(device.endFrame().has_value());
    EXPECT_EQ(errorCount(), 1u);
    EXPECT_NE(begin(), nullptr);
}

TEST_F(FakeDeviceTest, FailNextEndFrameEndsTheFrameWithoutKeepingItOrReporting)
{
    attach();
    const PipelineHandle pipeline = makePipeline();
    const BufferHandle buffer = makeBuffer();
    CommandList *const commands = begin();
    ASSERT_NE(commands, nullptr);
    commands->beginRendering(ColorTarget{});
    commands->bindPipeline(pipeline);
    commands->bindVertexBuffer(0, buffer);
    commands->draw(3);
    commands->draw(3);
    commands->endRendering();
    device.failNextEndFrame(ngen::makeError(ngen::ErrorCode::DeviceLost, "lost"));

    const auto result = device.endFrame();
    ASSERT_FALSE(result.has_value());
    EXPECT_EQ(result.error().code, ngen::ErrorCode::DeviceLost);
    EXPECT_EQ(result.error().message, "lost");
    EXPECT_TRUE(device.frames().empty());
    EXPECT_TRUE(messages.empty());

    const auto next = device.beginFrame();
    ASSERT_TRUE(next.has_value());
    EXPECT_NE(*next, nullptr);
    EXPECT_TRUE(messages.empty());
}

TEST_F(FakeDeviceTest, FailedEndFrameWithOpenPassSendsNoMessage)
{
    attach();
    CommandList *const commands = begin();
    commands->beginRendering(ColorTarget{});
    device.failNextEndFrame(ngen::makeError(ngen::ErrorCode::DeviceLost, "lost"));
    EXPECT_FALSE(device.endFrame().has_value());
    EXPECT_TRUE(messages.empty());
}

TEST_F(FakeDeviceTest, FailedEndFrameLetsResourcesDestroyedInItBeFreedOnceFramesComplete)
{
    attach();
    const BufferHandle buffer = makeBuffer();
    (void)begin();
    device.destroy(buffer);
    device.failNextEndFrame(ngen::makeError(ngen::ErrorCode::DeviceLost, "lost"));
    ASSERT_FALSE(device.endFrame().has_value());
    EXPECT_EQ(device.liveBuffers(), 1u);

    device.completeFrames();
    (void)begin();
    EXPECT_EQ(device.liveBuffers(), 0u);
}

TEST_F(FakeDeviceTest, FailureSetAgainBeforeUseReplacesTheEarlierOne)
{
    attach();
    device.failNextBeginFrame(ngen::makeError(ngen::ErrorCode::DeviceLost, "first"));
    device.failNextBeginFrame(ngen::makeError(ngen::ErrorCode::InvalidArgument, "second"));
    const auto result = device.beginFrame();
    ASSERT_FALSE(result.has_value());
    EXPECT_EQ(result.error().message, "second");

    ASSERT_TRUE(device.beginFrame().has_value());
    device.failNextEndFrame(ngen::makeError(ngen::ErrorCode::DeviceLost, "first"));
    device.failNextEndFrame(ngen::makeError(ngen::ErrorCode::InvalidArgument, "second"));
    const auto ended = device.endFrame();
    ASSERT_FALSE(ended.has_value());
    EXPECT_EQ(ended.error().message, "second");
}

TEST_F(FakeDeviceTest, PendingFailureDoesNotAffectOtherCalls)
{
    device.failNextBeginFrame(ngen::makeError(ngen::ErrorCode::DeviceLost, "lost"));
    device.failNextEndFrame(ngen::makeError(ngen::ErrorCode::DeviceLost, "lost"));
    attach();
    EXPECT_TRUE(device.createBuffer(BufferDescription{16, BufferUsage::Vertex}).has_value());
    device.onSuspended();
    EXPECT_TRUE(device.onResumed(NativeWindow{Win32Handles{}}, PixelSize{10, 10}).has_value());

    // Both failures are still pending.
    EXPECT_FALSE(device.beginFrame().has_value());
    EXPECT_FALSE(device.endFrame().has_value());
    EXPECT_TRUE(messages.empty());
}

// Textures and samplers

TEST_F(FakeDeviceTest, WriteTextureAcceptsExactlyWidthTimesHeightTimes4Bytes)
{
    const auto texture = device.createTexture(TextureDescription{4, 2});
    ASSERT_TRUE(texture.has_value());

    EXPECT_TRUE(device.writeTexture(*texture, std::vector<std::byte>(32)).has_value());
    for (const size_t size : {31u, 33u, 0u})
    {
        const auto result = device.writeTexture(*texture, std::vector<std::byte>(size));
        ASSERT_FALSE(result.has_value()) << size;
        EXPECT_EQ(result.error().code, ngen::ErrorCode::InvalidArgument);
    }
}

TEST_F(FakeDeviceTest, WriteTextureTakesExactlyTheTextureBytesOfEverySliceAndLayer)
{
    const auto volume = device.createTexture(
        TextureDescription{4, 2, TextureFormat::R8G8B8A8Unorm, TextureDimension::Texture3D, 3});
    const auto cubes = device.createTexture(
        TextureDescription{2, 2, TextureFormat::R8G8B8A8Unorm, TextureDimension::TextureCubeArray, 1, 12});
    ASSERT_TRUE(volume.has_value());
    ASSERT_TRUE(cubes.has_value());

    EXPECT_TRUE(device.writeTexture(*volume, std::vector<std::byte>(96)).has_value());
    EXPECT_FALSE(device.writeTexture(*volume, std::vector<std::byte>(32)).has_value());
    EXPECT_TRUE(device.writeTexture(*cubes, std::vector<std::byte>(192)).has_value());
    EXPECT_FALSE(device.writeTexture(*cubes, std::vector<std::byte>(16)).has_value());
}

TEST_F(FakeDeviceTest, ATextureOfAnotherDimensionThanItsBindingsIsInvalidArgumentNamingBoth)
{
    const auto array = device.createTexture(
        TextureDescription{2, 2, TextureFormat::R8G8B8A8Unorm, TextureDimension::Texture2DArray});
    ASSERT_TRUE(array.has_value());

    const auto group = device.createBindGroup(
        BindGroupDescription{BindGroupLayout{{{5, BindingKind::SampledTexture}}}, {{5, *array}}});

    ASSERT_FALSE(group.has_value());
    EXPECT_EQ(group.error().code, ngen::ErrorCode::InvalidArgument);
    for (const char *const part : {"binding 5", "Texture2D,", "Texture2DArray"})
    {
        EXPECT_NE(group.error().message.find(part), std::string::npos) << group.error().message;
    }
    EXPECT_EQ(device.liveBindGroups(), 0u);
    EXPECT_TRUE(device
                    .createBindGroup(BindGroupDescription{
                        BindGroupLayout{{{5, BindingKind::SampledTexture, 1, TextureDimension::Texture2DArray}}},
                        {{5, *array}}})
                    .has_value());
}

TEST_F(FakeDeviceTest, WriteTextureToNullOrStaleHandleIsInvalidArgument)
{
    const std::vector<std::byte> pixels(4);
    const auto null = device.writeTexture(TextureHandle{}, pixels);
    ASSERT_FALSE(null.has_value());
    EXPECT_EQ(null.error().code, ngen::ErrorCode::InvalidArgument);

    const auto texture = device.createTexture(TextureDescription{1, 1});
    ASSERT_TRUE(texture.has_value());
    device.destroy(*texture);
    const auto stale = device.writeTexture(*texture, pixels);
    ASSERT_FALSE(stale.has_value());
    EXPECT_EQ(stale.error().code, ngen::ErrorCode::InvalidArgument);
}

TEST_F(FakeDeviceTest, CreateTextureOutOfRangeIsInvalidArgumentNamingWidth)
{
    for (const uint32_t width : {0u, 4097u})
    {
        const auto result = device.createTexture(TextureDescription{width, 4});
        ASSERT_FALSE(result.has_value()) << width;
        EXPECT_EQ(result.error().code, ngen::ErrorCode::InvalidArgument);
        EXPECT_NE(result.error().message.find("width"), std::string::npos) << result.error().message;
    }
    EXPECT_EQ(device.liveTextures(), 0u);
}

TEST_F(FakeDeviceTest, TextureAndSamplerDestroyedDuringFrameAreFreedByNextBeginFrameAfterCompletion)
{
    attach();
    const auto texture = device.createTexture(TextureDescription{2, 2});
    const auto sampler = device.createSampler(SamplerDescription{});
    ASSERT_TRUE(texture.has_value());
    ASSERT_TRUE(sampler.has_value());
    EXPECT_EQ(device.liveTextures(), 1u);
    EXPECT_EQ(device.liveSamplers(), 1u);

    (void)begin();
    device.destroy(*texture);
    device.destroy(*sampler);
    ASSERT_TRUE(device.endFrame().has_value());
    EXPECT_EQ(device.liveTextures(), 1u);
    EXPECT_EQ(device.liveSamplers(), 1u);

    device.completeFrames();
    (void)begin();
    EXPECT_EQ(device.liveTextures(), 0u);
    EXPECT_EQ(device.liveSamplers(), 0u);
}

TEST_F(FakeDeviceTest, DestroyingNullOrStaleTextureAndSamplerIsIgnored)
{
    const auto texture = device.createTexture(TextureDescription{2, 2});
    ASSERT_TRUE(texture.has_value());
    const auto sampler = device.createSampler(SamplerDescription{});
    ASSERT_TRUE(sampler.has_value());
    device.destroy(*texture);
    device.destroy(*texture);
    device.destroy(*sampler);
    device.destroy(*sampler);
    device.destroy(TextureHandle{});
    device.destroy(SamplerHandle{});
    EXPECT_EQ(device.liveTextures(), 1u); // retired once, still waiting for beginFrame
    EXPECT_EQ(device.liveSamplers(), 1u);
    EXPECT_TRUE(messages.empty());
}

TEST_F(FakeDeviceTest, WriteTextureWhileRecordingSucceedsWithNoMessage)
{
    attach();
    const auto texture = device.createTexture(TextureDescription{2, 2});
    ASSERT_TRUE(texture.has_value());
    (void)begin();
    EXPECT_TRUE(device.writeTexture(*texture, std::vector<std::byte>(16)).has_value());
    ASSERT_TRUE(device.endFrame().has_value());
    EXPECT_TRUE(messages.empty());
}

TEST_F(FakeDeviceTest, WriteTextureFinishesSubmittedFramesSoDestroyedResourcesAreFreedByNextBeginFrame)
{
    attach();
    const auto texture = device.createTexture(TextureDescription{2, 2});
    ASSERT_TRUE(texture.has_value());
    const BufferHandle buffer = makeBuffer();
    (void)begin();
    device.destroy(buffer);
    ASSERT_TRUE(device.endFrame().has_value());
    EXPECT_EQ(device.liveBuffers(), 1u);

    ASSERT_TRUE(device.writeTexture(*texture, std::vector<std::byte>(16)).has_value());
    (void)begin();
    EXPECT_EQ(device.liveBuffers(), 0u);
}

TEST_F(FakeDeviceTest, FailedWriteTextureDoesNotFinishSubmittedFrames)
{
    attach();
    const auto texture = device.createTexture(TextureDescription{2, 2});
    ASSERT_TRUE(texture.has_value());
    const BufferHandle buffer = makeBuffer();
    (void)begin();
    device.destroy(buffer);
    ASSERT_TRUE(device.endFrame().has_value());

    EXPECT_FALSE(device.writeTexture(*texture, std::vector<std::byte>(15)).has_value());
    EXPECT_FALSE(device.writeTexture(TextureHandle{}, std::vector<std::byte>(16)).has_value());
    (void)begin();
    EXPECT_EQ(device.liveBuffers(), 1u);
}

// Bind groups and push constants

namespace
{
    BindGroupLayout textureAndSampler()
    {
        return BindGroupLayout{{{0, BindingKind::SampledTexture}, {1, BindingKind::Sampler}}};
    }

    // A pipeline whose Material layout is {0: SampledTexture, 1: Sampler}, with 8 bytes of push constants, and a
    // Material group of a texture and a sampler for it.
    class FakeDeviceBindGroupTest : public FakeDeviceTest
    {
    protected:
        FakeDeviceBindGroupTest()
        {
            texture = device.createTexture(TextureDescription{2, 2}).value();
            sampler = device.createSampler(SamplerDescription{}).value();
            pipeline = makePipeline(materialPipeline());
            group = makeMaterialGroup();
        }

        GraphicsPipelineDescription materialPipeline()
        {
            GraphicsPipelineDescription description;
            description.vertex = {makeShader(), "main"};
            description.fragment = {makeShader(), "main"};
            description.groups[static_cast<uint32_t>(BindingSlot::Material)] = textureAndSampler();
            description.pushConstantSize = 8;
            return description;
        }

        PipelineHandle makePipeline(const GraphicsPipelineDescription &description)
        {
            const auto created = device.createPipeline(description);
            EXPECT_TRUE(created.has_value()) << (created.has_value() ? "" : created.error().message);
            return created.value_or(PipelineHandle{});
        }

        BindGroupHandle makeMaterialGroup()
        {
            const auto created =
                device.createBindGroup(BindGroupDescription{textureAndSampler(), {{0, texture}, {1, sampler}}});
            EXPECT_TRUE(created.has_value()) << (created.has_value() ? "" : created.error().message);
            return created.value_or(BindGroupHandle{});
        }

        // Begins a frame and a pass with the material pipeline bound.
        CommandList *beginPassWithPipeline()
        {
            attach();
            CommandList *const commands = begin();
            if (commands != nullptr)
            {
                commands->beginRendering(ColorTarget{});
                commands->bindPipeline(pipeline);
            }
            return commands;
        }

        // The commands of the only frame after the barrier, beginRendering and bindPipeline, and before
        // endRendering.
        std::vector<RecordedCommand> afterBindPipeline() const
        {
            EXPECT_EQ(device.frames().size(), 1u);
            const std::vector<RecordedCommand> &frame = device.frames().front();
            EXPECT_GE(frame.size(), 4u);
            return std::vector<RecordedCommand>(frame.begin() + 3, frame.end() - 1);
        }

        const std::array<std::byte, 8> eightBytes{std::byte{1}, std::byte{2}, std::byte{3}, std::byte{4},
                                                  std::byte{5}, std::byte{6}, std::byte{7}, std::byte{8}};
        TextureHandle texture;
        SamplerHandle sampler;
        PipelineHandle pipeline;
        BindGroupHandle group;
    };
} // namespace

// Acceptance: bindPipeline, bindGroup(Material, g), pushConstants(8 bytes), draw(4) records those four commands with
// those arguments.
TEST_F(FakeDeviceBindGroupTest, APassBindingAGroupAndPushConstantsRecordsThemWithTheirArguments)
{
    CommandList *const commands = beginPassWithPipeline();
    ASSERT_NE(commands, nullptr);
    commands->bindGroup(BindingSlot::Material, group);
    commands->pushConstants(eightBytes);
    commands->draw(4);
    commands->endRendering();
    ASSERT_TRUE(device.endFrame().has_value());

    ASSERT_EQ(device.frames().size(), 1u);
    const std::vector<RecordedCommand> expected{
        Barrier{SwapChainImage{}, ResourceState::Undefined, ResourceState::ColorAttachment},
        BeginRenderingCommand{ColorTarget{}},
        BindPipelineCommand{pipeline},
        BindGroupCommand{BindingSlot::Material, group},
        PushConstantsCommand{std::vector<std::byte>(eightBytes.begin(), eightBytes.end())},
        DrawCommand{4, 1, 0, 0},
        EndRenderingCommand{},
    };
    EXPECT_EQ(device.frames()[0], expected);
    EXPECT_TRUE(messages.empty());
}

// Acceptance: in that pass, draw(4) with no group bound records nothing and sends one Error.
TEST_F(FakeDeviceBindGroupTest, DrawWithNoGroupBoundRecordsNothingAndSendsOneError)
{
    CommandList *const commands = beginPassWithPipeline();
    ASSERT_NE(commands, nullptr);
    commands->pushConstants(eightBytes);
    commands->draw(4);
    commands->endRendering();
    ASSERT_TRUE(device.endFrame().has_value());

    EXPECT_EQ(afterBindPipeline(), (std::vector<RecordedCommand>{PushConstantsCommand{
                                       std::vector<std::byte>(eightBytes.begin(), eightBytes.end())}}));
    ASSERT_EQ(messages.size(), 1u);
    EXPECT_EQ(messages[0].severity, Severity::Error);
}

// Acceptance: bindGroup(Material, g) after the texture g was made from is destroyed records nothing and sends one
// Error, naming the binding.
TEST_F(FakeDeviceBindGroupTest, BindingAGroupWhoseTextureWasDestroyedRecordsNothingAndSendsOneErrorNamingTheBinding)
{
    device.destroy(texture);
    EXPECT_EQ(device.liveBindGroups(), 1u); // the group stays alive

    CommandList *const commands = beginPassWithPipeline();
    ASSERT_NE(commands, nullptr);
    commands->bindGroup(BindingSlot::Material, group);
    commands->endRendering();
    ASSERT_TRUE(device.endFrame().has_value());

    EXPECT_TRUE(afterBindPipeline().empty());
    ASSERT_EQ(messages.size(), 1u);
    EXPECT_EQ(messages[0].severity, Severity::Error);
    EXPECT_NE(messages[0].text.find("binding 0"), std::string::npos) << messages[0].text;
}

TEST_F(FakeDeviceBindGroupTest, BindingAGroupWhoseSamplerWasDestroyedNamesItsBinding)
{
    device.destroy(sampler);
    CommandList *const commands = beginPassWithPipeline();
    ASSERT_NE(commands, nullptr);
    commands->bindGroup(BindingSlot::Material, group);
    commands->endRendering();
    ASSERT_TRUE(device.endFrame().has_value());

    EXPECT_TRUE(afterBindPipeline().empty());
    ASSERT_EQ(messages.size(), 1u);
    EXPECT_NE(messages[0].text.find("binding 1"), std::string::npos) << messages[0].text;
}

// Acceptance: createBindGroup with layout {0: SampledTexture} and a SamplerHandle at binding 0 returns
// InvalidArgument naming binding 0.
TEST_F(FakeDeviceBindGroupTest, CreateBindGroupWithAnEntryOfTheWrongKindIsInvalidArgumentNamingTheBinding)
{
    const auto created = device.createBindGroup(
        BindGroupDescription{BindGroupLayout{{{0, BindingKind::SampledTexture}}}, {{0, sampler}}});
    ASSERT_FALSE(created.has_value());
    EXPECT_EQ(created.error().code, ngen::ErrorCode::InvalidArgument);
    EXPECT_NE(created.error().message.find("binding 0"), std::string::npos) << created.error().message;
    EXPECT_EQ(device.liveBindGroups(), 1u); // only the fixture's
}

// Acceptance: a bind group created after beginFrame is accepted by bindGroup in that frame's pass.
TEST_F(FakeDeviceBindGroupTest, AGroupCreatedWhileRecordingIsAcceptedInThatFramesPass)
{
    attach();
    CommandList *const commands = begin();
    ASSERT_NE(commands, nullptr);
    const BindGroupHandle late = makeMaterialGroup();
    commands->beginRendering(ColorTarget{});
    commands->bindPipeline(pipeline);
    commands->bindGroup(BindingSlot::Material, late);
    commands->endRendering();
    ASSERT_TRUE(device.endFrame().has_value());

    EXPECT_EQ(afterBindPipeline(), (std::vector<RecordedCommand>{BindGroupCommand{BindingSlot::Material, late}}));
    EXPECT_TRUE(messages.empty());
}

// Acceptance: with that pipeline bound, pushConstants of 4 bytes records nothing and sends one Error.
TEST_F(FakeDeviceBindGroupTest, PushConstantsOfTheWrongSizeRecordNothingAndSendOneError)
{
    CommandList *const commands = beginPassWithPipeline();
    ASSERT_NE(commands, nullptr);
    commands->pushConstants(std::span(eightBytes).first(4));
    ASSERT_EQ(messages.size(), 1u);
    EXPECT_EQ(messages[0].severity, Severity::Error);
    commands->pushConstants(std::vector<std::byte>(12));
    EXPECT_EQ(messages.size(), 2u);
    commands->endRendering();
    ASSERT_TRUE(device.endFrame().has_value());

    EXPECT_TRUE(afterBindPipeline().empty());
}

// Acceptance: a pipeline with 13 UniformBuffer bindings across its layouts makes createPipeline return
// InvalidArgument.
TEST_F(FakeDeviceBindGroupTest, APipelineWith13UniformBuffersIsInvalidArgument)
{
    GraphicsPipelineDescription description = materialPipeline();
    for (uint32_t binding = 0; binding < 7; ++binding)
    {
        description.groups[0].bindings.push_back({binding, BindingKind::UniformBuffer});
    }
    for (uint32_t binding = 0; binding < 6; ++binding)
    {
        description.groups[1].bindings.push_back({binding, BindingKind::UniformBuffer});
    }
    const auto created = device.createPipeline(description);
    ASSERT_FALSE(created.has_value());
    EXPECT_EQ(created.error().code, ngen::ErrorCode::InvalidArgument);
    EXPECT_NE(created.error().message.find("UniformBuffer"), std::string::npos) << created.error().message;
    EXPECT_EQ(device.livePipelines(), 1u); // only the fixture's
}

// Acceptance: a bind group destroyed during frame 1 is counted by liveBindGroups() until completeFrames() and the
// next beginFrame.
TEST_F(FakeDeviceBindGroupTest, AGroupDestroyedDuringAFrameIsFreedByTheNextBeginFrameAfterCompletion)
{
    attach();
    EXPECT_EQ(device.liveBindGroups(), 1u);
    (void)begin();
    device.destroy(group);
    ASSERT_TRUE(device.endFrame().has_value());
    EXPECT_EQ(device.liveBindGroups(), 1u);

    (void)begin();
    ASSERT_TRUE(device.endFrame().has_value());
    EXPECT_EQ(device.liveBindGroups(), 1u); // frame 1 has not finished

    device.completeFrames();
    (void)begin();
    EXPECT_EQ(device.liveBindGroups(), 0u);
}

TEST_F(FakeDeviceBindGroupTest, DestroyingANullOrStaleGroupIsIgnored)
{
    device.destroy(group);
    device.destroy(group);
    device.destroy(BindGroupHandle{});
    EXPECT_EQ(device.liveBindGroups(), 1u); // retired once, still waiting for beginFrame
    EXPECT_TRUE(messages.empty());
}

TEST_F(FakeDeviceBindGroupTest, CreateBindGroupNamingANullOrStaleHandleIsInvalidArgumentNamingTheBinding)
{
    const auto stale = device.createSampler(SamplerDescription{}).value();
    device.destroy(stale);
    for (const SamplerHandle bad : {SamplerHandle{}, stale})
    {
        const auto created =
            device.createBindGroup(BindGroupDescription{textureAndSampler(), {{0, texture}, {1, bad}}});
        ASSERT_FALSE(created.has_value());
        EXPECT_EQ(created.error().code, ngen::ErrorCode::InvalidArgument);
        // The shared check's error as it is, which the Vulkan device returns too.
        EXPECT_EQ(created.error().message, "BindGroupDescription.entries: binding 1 names a null or stale SamplerHandle");
    }
    EXPECT_EQ(device.liveBindGroups(), 1u);
}

TEST_F(FakeDeviceBindGroupTest, AUniformBufferEntryNeedsUniformUsage)
{
    const BindGroupLayout layout{{{3, BindingKind::UniformBuffer}}};
    const auto vertexOnly = device.createBindGroup(BindGroupDescription{layout, {{3, makeBuffer(64, BufferUsage::Vertex)}}});
    ASSERT_FALSE(vertexOnly.has_value());
    EXPECT_EQ(vertexOnly.error().code, ngen::ErrorCode::InvalidArgument);
    EXPECT_NE(vertexOnly.error().message.find("binding 3"), std::string::npos) << vertexOnly.error().message;

    const auto uniform = device.createBindGroup(
        BindGroupDescription{layout, {{3, makeBuffer(64, BufferUsage::Vertex | BufferUsage::Uniform)}}});
    EXPECT_TRUE(uniform.has_value());
}

TEST_F(FakeDeviceBindGroupTest, BindGroupAndPushConstantsOutsideAPassOrWithNoPipelineInThePassAreSkipped)
{
    attach();
    CommandList *const commands = begin();
    ASSERT_NE(commands, nullptr);
    commands->bindGroup(BindingSlot::Material, group);
    commands->pushConstants(eightBytes);
    EXPECT_EQ(errorCount(), 2u) << "outside a pass";

    commands->beginRendering(ColorTarget{});
    commands->bindGroup(BindingSlot::Material, group);
    commands->pushConstants(eightBytes);
    EXPECT_EQ(errorCount(), 4u) << "no pipeline bound";
    commands->bindPipeline(pipeline);
    commands->endRendering();

    // A pipeline bound in an earlier pass is not bound in this one.
    commands->beginRendering(ColorTarget{LoadOp::Load, StoreOp::Store});
    commands->bindGroup(BindingSlot::Material, group);
    commands->pushConstants(eightBytes);
    EXPECT_EQ(errorCount(), 6u) << "pipeline bound in an earlier pass";
    commands->endRendering();
    ASSERT_TRUE(device.endFrame().has_value());

    for (const RecordedCommand &command : device.frames()[0])
    {
        EXPECT_FALSE(std::holds_alternative<BindGroupCommand>(command));
        EXPECT_FALSE(std::holds_alternative<PushConstantsCommand>(command));
    }
}

TEST_F(FakeDeviceBindGroupTest, BindingANullOrStaleGroupIsSkippedWithAnError)
{
    const BindGroupHandle stale = makeMaterialGroup();
    device.destroy(stale);
    CommandList *const commands = beginPassWithPipeline();
    ASSERT_NE(commands, nullptr);
    commands->bindGroup(BindingSlot::Material, BindGroupHandle{});
    commands->bindGroup(BindingSlot::Material, stale);
    commands->endRendering();
    ASSERT_TRUE(device.endFrame().has_value());

    EXPECT_TRUE(afterBindPipeline().empty());
    EXPECT_EQ(errorCount(), 2u);
}

TEST_F(FakeDeviceBindGroupTest, BindingAGroupWhoseLayoutDiffersFromThePipelinesAtThatSlotIsSkipped)
{
    CommandList *const commands = beginPassWithPipeline();
    ASSERT_NE(commands, nullptr);
    // The right layout at the wrong slot, where the pipeline's layout is empty.
    commands->bindGroup(BindingSlot::Frame, group);
    EXPECT_EQ(errorCount(), 1u);

    // A different layout at the right slot.
    const auto textureOnly =
        device.createBindGroup(BindGroupDescription{BindGroupLayout{{{0, BindingKind::SampledTexture}}}, {{0, texture}}});
    ASSERT_TRUE(textureOnly.has_value());
    commands->bindGroup(BindingSlot::Material, *textureOnly);
    EXPECT_EQ(errorCount(), 2u);
    commands->endRendering();
    ASSERT_TRUE(device.endFrame().has_value());

    EXPECT_TRUE(afterBindPipeline().empty());
}

TEST_F(FakeDeviceBindGroupTest, DrawWithPushConstantsUnsetRecordsNothingAndSendsOneError)
{
    CommandList *const commands = beginPassWithPipeline();
    ASSERT_NE(commands, nullptr);
    commands->bindGroup(BindingSlot::Material, group);
    commands->draw(4);
    commands->endRendering();
    ASSERT_TRUE(device.endFrame().has_value());

    EXPECT_EQ(afterBindPipeline(), (std::vector<RecordedCommand>{BindGroupCommand{BindingSlot::Material, group}}));
    ASSERT_EQ(messages.size(), 1u);
    EXPECT_EQ(messages[0].severity, Severity::Error);
}

namespace
{
    bool namesMissingMaterialGroup(const std::string &text)
    {
        return text.find("slot 2") != std::string::npos && text.find("group") != std::string::npos;
    }

    bool namesMissingPushConstants(const std::string &text)
    {
        return text.find("push constants") != std::string::npos && text.find("slot") == std::string::npos;
    }
} // namespace

TEST_F(FakeDeviceBindGroupTest, BindPipelineClearsEveryBoundGroup)
{
    CommandList *const commands = beginPassWithPipeline();
    ASSERT_NE(commands, nullptr);
    commands->bindGroup(BindingSlot::Material, group);
    commands->pushConstants(eightBytes);
    commands->bindPipeline(pipeline);
    // The push constants are set again, so only the cleared group stands between this draw and recording.
    commands->pushConstants(eightBytes);
    commands->draw(4);
    ASSERT_EQ(messages.size(), 1u);
    EXPECT_EQ(messages[0].severity, Severity::Error);
    EXPECT_TRUE(namesMissingMaterialGroup(messages[0].text)) << messages[0].text;
    commands->endRendering();
    ASSERT_TRUE(device.endFrame().has_value());

    for (const RecordedCommand &command : afterBindPipeline())
    {
        EXPECT_FALSE(std::holds_alternative<DrawCommand>(command));
    }
}

TEST_F(FakeDeviceBindGroupTest, BindPipelineClearsThePushConstants)
{
    CommandList *const commands = beginPassWithPipeline();
    ASSERT_NE(commands, nullptr);
    commands->bindGroup(BindingSlot::Material, group);
    commands->pushConstants(eightBytes);
    commands->bindPipeline(pipeline);
    // The group is bound again, so only the cleared push constants stand between this draw and recording.
    commands->bindGroup(BindingSlot::Material, group);
    commands->draw(4);
    ASSERT_EQ(messages.size(), 1u);
    EXPECT_TRUE(namesMissingPushConstants(messages[0].text)) << messages[0].text;
    commands->pushConstants(eightBytes);
    commands->draw(4);
    EXPECT_EQ(messages.size(), 1u);
    commands->endRendering();
    ASSERT_TRUE(device.endFrame().has_value());

    const std::vector<RecordedCommand> commandsAfter = afterBindPipeline();
    ASSERT_FALSE(commandsAfter.empty());
    EXPECT_EQ(commandsAfter.back(), (RecordedCommand{DrawCommand{4, 1, 0, 0}}));
    EXPECT_EQ(std::ranges::count_if(commandsAfter,
                                    [](const RecordedCommand &c) { return std::holds_alternative<DrawCommand>(c); }),
              1);
}

TEST_F(FakeDeviceBindGroupTest, GroupsLastUntilTheEndOfTheirPass)
{
    CommandList *const commands = beginPassWithPipeline();
    ASSERT_NE(commands, nullptr);
    commands->bindGroup(BindingSlot::Material, group);
    commands->pushConstants(eightBytes);
    commands->draw(4);
    commands->endRendering();
    EXPECT_TRUE(messages.empty());

    // The pipeline is still bound in the next pass, but its group is not. (Nothing can be bound in this pass
    // without binding the pipeline again, which clears everything itself, so the draw's message tells which is
    // missing: a group is checked before the push constants.)
    commands->beginRendering(ColorTarget{LoadOp::Load, StoreOp::Store});
    commands->draw(4);
    ASSERT_EQ(messages.size(), 1u);
    EXPECT_TRUE(namesMissingMaterialGroup(messages[0].text)) << messages[0].text;
    commands->endRendering();
    ASSERT_TRUE(device.endFrame().has_value());
}

TEST_F(FakeDeviceBindGroupTest, PushConstantsLastUntilTheEndOfTheirPass)
{
    // A pipeline with push constants and no groups, so only the push constants can be missing.
    GraphicsPipelineDescription description = materialPipeline();
    description.groups = {};
    const PipelineHandle pushOnly = makePipeline(description);

    attach();
    CommandList *const commands = begin();
    ASSERT_NE(commands, nullptr);
    commands->beginRendering(ColorTarget{});
    commands->bindPipeline(pushOnly);
    commands->pushConstants(eightBytes);
    commands->draw(4);
    commands->endRendering();
    EXPECT_TRUE(messages.empty());

    commands->beginRendering(ColorTarget{LoadOp::Load, StoreOp::Store});
    commands->draw(4);
    ASSERT_EQ(messages.size(), 1u);
    EXPECT_TRUE(namesMissingPushConstants(messages[0].text)) << messages[0].text;
    commands->endRendering();
    ASSERT_TRUE(device.endFrame().has_value());
}

TEST_F(FakeDeviceBindGroupTest, APipelineWithEmptyLayoutsAndNoPushConstantsDrawsWithNoGroupBound)
{
    attach();
    const PipelineHandle plain = FakeDeviceTest::makePipeline();
    const BufferHandle vertices = makeBuffer();
    CommandList *const commands = begin();
    ASSERT_NE(commands, nullptr);
    commands->beginRendering(ColorTarget{});
    commands->bindPipeline(plain);
    commands->bindVertexBuffer(0, vertices);
    commands->pushConstants({});
    commands->draw(3);
    commands->endRendering();
    ASSERT_TRUE(device.endFrame().has_value());

    EXPECT_EQ(afterBindPipeline(), (std::vector<RecordedCommand>{BindVertexBufferCommand{0, vertices, 0},
                                                                 PushConstantsCommand{}, DrawCommand{3, 1, 0, 0}}));
    EXPECT_TRUE(messages.empty());
}

TEST_F(FakeDeviceBindGroupTest, DestroyingTheBoundPipelineLeavesItsBindingRulesInPlace)
{
    // Destroying the pipeline while it is bound leaves what draw needs of it in place.
    CommandList *const commands = beginPassWithPipeline();
    ASSERT_NE(commands, nullptr);
    device.destroy(pipeline);
    commands->bindGroup(BindingSlot::Material, group);
    commands->pushConstants(eightBytes);
    commands->draw(4);
    commands->endRendering();
    ASSERT_TRUE(device.endFrame().has_value());

    EXPECT_EQ(afterBindPipeline().size(), 3u);
    EXPECT_TRUE(messages.empty());
}

// Draw range checks

namespace
{
    class FakeDeviceDrawRangeTest : public FakeDeviceTest
    {
    protected:
        // One binding of the given stride and rate with a single attribute at offset 0.
        PipelineHandle makeBindingPipeline(const uint32_t stride, const Format format, const bool perInstance)
        {
            GraphicsPipelineDescription description;
            description.vertex = {makeShader(), "main"};
            description.fragment = {makeShader(), "main"};
            description.bindings = {{0, stride, perInstance}};
            description.attributes = {{0, 0, format, 0}};
            auto pipeline = device.createPipeline(description);
            EXPECT_TRUE(pipeline.has_value());
            return pipeline.value_or(PipelineHandle{});
        }

        // Records one draw in a fresh frame with the pipeline bound to a buffer at the offset; returns how many draws
        // were recorded.
        template <typename Draw>
        size_t drawCount(const PipelineHandle pipeline, const BufferHandle buffer, const uint64_t offset,
                         const Draw &draw)
        {
            CommandList *const commands = begin();
            EXPECT_NE(commands, nullptr);
            commands->beginRendering(ColorTarget{});
            commands->bindPipeline(pipeline);
            commands->bindVertexBuffer(0, buffer, offset);
            draw(*commands);
            commands->endRendering();
            EXPECT_TRUE(device.endFrame().has_value());
            return static_cast<size_t>(std::ranges::count_if(device.frames().back(), [](const RecordedCommand &c) {
                return std::holds_alternative<DrawCommand>(c);
            }));
        }

        // The messages sent since the last call.
        std::vector<Message> takeMessages()
        {
            std::vector<Message> taken = std::move(messages);
            messages.clear();
            return taken;
        }
    };
} // namespace

TEST_F(FakeDeviceDrawRangeTest, DrawIsRecordedInsideTheVertexBufferAndSkippedWithAnErrorNamingTheBindingPastIt)
{
    attach();
    const PipelineHandle pipeline = makeBindingPipeline(12, Format::R32G32B32Float, false);
    const BufferHandle buffer = makeBuffer(36);

    EXPECT_EQ(drawCount(pipeline, buffer, 0, [](CommandList &c) { c.draw(3); }), 1u);
    EXPECT_TRUE(takeMessages().empty());

    EXPECT_EQ(drawCount(pipeline, buffer, 0, [](CommandList &c) { c.draw(4); }), 0u);
    std::vector<Message> sent = takeMessages();
    ASSERT_EQ(sent.size(), 1u);
    EXPECT_EQ(sent[0].severity, Severity::Error);
    EXPECT_NE(sent[0].text.find("vertex binding 0"), std::string::npos) << sent[0].text;

    EXPECT_EQ(drawCount(pipeline, buffer, 0, [](CommandList &c) { c.draw(3, 1, 1); }), 0u);
    sent = takeMessages();
    ASSERT_EQ(sent.size(), 1u);
    EXPECT_EQ(sent[0].severity, Severity::Error);
    EXPECT_NE(sent[0].text.find("vertex binding 0"), std::string::npos) << sent[0].text;

    EXPECT_EQ(drawCount(pipeline, buffer, 0, [](CommandList &c) { c.draw(0); }), 1u);
    EXPECT_TRUE(takeMessages().empty());
}

TEST_F(FakeDeviceDrawRangeTest, DrawCountsTheBufferOffsetBoundAt)
{
    attach();
    const PipelineHandle pipeline = makeBindingPipeline(12, Format::R32G32B32Float, false);
    const BufferHandle buffer = makeBuffer(36);

    EXPECT_EQ(drawCount(pipeline, buffer, 12, [](CommandList &c) { c.draw(2); }), 1u);
    EXPECT_TRUE(takeMessages().empty());
    EXPECT_EQ(drawCount(pipeline, buffer, 12, [](CommandList &c) { c.draw(3); }), 0u);
    const std::vector<Message> sent = takeMessages();
    ASSERT_EQ(sent.size(), 1u);
    EXPECT_EQ(sent[0].severity, Severity::Error);
}

TEST_F(FakeDeviceDrawRangeTest, DrawIndexedIsRecordedInsideTheIndexBufferAndSkippedWithAnErrorPastIt)
{
    attach();
    const PipelineHandle pipeline = makeBindingPipeline(12, Format::R32G32B32Float, false);
    const BufferHandle vertices = makeBuffer(36);
    const BufferHandle indices = makeBuffer(12, BufferUsage::Index);
    const auto run = [&](const auto &draw) {
        CommandList *const commands = begin();
        EXPECT_NE(commands, nullptr);
        commands->beginRendering(ColorTarget{});
        commands->bindPipeline(pipeline);
        commands->bindVertexBuffer(0, vertices);
        commands->bindIndexBuffer(indices, IndexType::Uint16);
        draw(*commands);
        commands->endRendering();
        EXPECT_TRUE(device.endFrame().has_value());
        return std::ranges::count_if(device.frames().back(),
                                     [](const RecordedCommand &c) { return std::holds_alternative<DrawIndexedCommand>(c); });
    };

    EXPECT_EQ(run([](CommandList &c) { c.drawIndexed(6); }), 1);
    EXPECT_TRUE(takeMessages().empty());

    EXPECT_EQ(run([](CommandList &c) { c.drawIndexed(6, 1, 1); }), 0);
    std::vector<Message> sent = takeMessages();
    ASSERT_EQ(sent.size(), 1u);
    EXPECT_EQ(sent[0].severity, Severity::Error);
    EXPECT_NE(sent[0].text.find("index buffer"), std::string::npos) << sent[0].text;

    EXPECT_EQ(run([](CommandList &c) { c.drawIndexed(7); }), 0);
    sent = takeMessages();
    ASSERT_EQ(sent.size(), 1u);
    EXPECT_EQ(sent[0].severity, Severity::Error);
}

TEST_F(FakeDeviceDrawRangeTest, APerInstanceBindingIsCheckedAgainstTheInstanceCount)
{
    attach();
    const PipelineHandle pipeline = makeBindingPipeline(16, Format::R32G32B32A32Float, true);
    const BufferHandle buffer = makeBuffer(32);

    EXPECT_EQ(drawCount(pipeline, buffer, 0, [](CommandList &c) { c.draw(3, 2); }), 1u);
    EXPECT_TRUE(takeMessages().empty());
    EXPECT_EQ(drawCount(pipeline, buffer, 0, [](CommandList &c) { c.draw(3, 3); }), 0u);
    const std::vector<Message> sent = takeMessages();
    ASSERT_EQ(sent.size(), 1u);
    EXPECT_EQ(sent[0].severity, Severity::Error);
}

// Frame counts and buffer ranges

TEST_F(FakeDeviceTest, FramesBegunAndFinishedFollowTheFramesAndCompletion)
{
    EXPECT_EQ(device.framesBegun(), 0u);
    EXPECT_EQ(device.framesFinished(), 0u);
    EXPECT_EQ(device.beginFrame().value_or(nullptr), nullptr); // no window: no frame begins
    EXPECT_EQ(device.framesBegun(), 0u);

    attach();
    ASSERT_NE(begin(), nullptr);
    ASSERT_TRUE(device.endFrame().has_value());
    EXPECT_EQ(device.framesBegun(), 1u);
    EXPECT_EQ(device.framesFinished(), 0u);
    device.completeFrames();
    EXPECT_EQ(device.framesBegun(), 1u);
    EXPECT_EQ(device.framesFinished(), 1u);

    ASSERT_NE(begin(), nullptr);
    EXPECT_EQ(device.framesBegun(), 2u);
    EXPECT_EQ(device.framesFinished(), 1u);
    device.waitIdle();
    EXPECT_EQ(device.framesBegun(), 2u);
    EXPECT_EQ(device.framesFinished(), 1u);
}

TEST_F(FakeDeviceTest, AThirdFrameWithNeitherEarlierOneCompletedFinishesTheOldest)
{
    attach();
    for (int i = 0; i < 2; ++i)
    {
        ASSERT_NE(begin(), nullptr);
        ASSERT_TRUE(device.endFrame().has_value());
    }
    ASSERT_NE(begin(), nullptr);
    EXPECT_EQ(device.framesBegun(), 3u);
    EXPECT_EQ(device.framesFinished(), 1u);
}

TEST_F(FakeDeviceTest, AFrameWhoseEndFrameFailedIsCountedLikeAnyOther)
{
    attach();
    device.failNextEndFrame(ngen::makeError(ngen::ErrorCode::DeviceLost, "for the test"));
    ASSERT_NE(begin(), nullptr);
    ASSERT_FALSE(device.endFrame().has_value());
    EXPECT_EQ(device.framesBegun(), 1u);
    EXPECT_EQ(device.framesFinished(), 0u);
    device.completeFrames();
    EXPECT_EQ(device.framesFinished(), 1u);
}

TEST_F(FakeDeviceTest, ABufferRangeInABindGroupMustBeAlignedAndInsideItsBuffer)
{
    EXPECT_EQ(device.bufferOffsetAlignment(), 256u);
    const BindGroupLayout layout{{{0, BindingKind::UniformBuffer}}};
    const BufferHandle buffer = makeBuffer(1024, BufferUsage::Uniform);
    const auto create = [&](const BufferRange &range) {
        return device.createBindGroup(BindGroupDescription{layout, {{0, range}}});
    };

    EXPECT_TRUE(create({buffer, 256, 16}).has_value());
    EXPECT_TRUE(create({buffer, 768, 256}).has_value());

    const std::array<BufferRange, 5> refused = {{{buffer, 16, 16},
                                                 {buffer, 768, 257},
                                                 {buffer, 1024, 16},
                                                 {buffer, std::numeric_limits<uint64_t>::max() - 255, 512},
                                                 {buffer, 256, 0}}};
    for (const BufferRange &range : refused)
    {
        SCOPED_TRACE(std::to_string(range.offset) + ", " + std::to_string(range.size));
        const auto group = create(range);
        ASSERT_FALSE(group.has_value());
        EXPECT_EQ(group.error().code, ngen::ErrorCode::InvalidArgument);
        EXPECT_NE(group.error().message.find("binding 0"), std::string::npos) << group.error().message;
    }

    const auto vertexOnly = create({makeBuffer(1024, BufferUsage::Vertex), 0, 16});
    ASSERT_FALSE(vertexOnly.has_value());
    EXPECT_EQ(vertexOnly.error().code, ngen::ErrorCode::InvalidArgument);
    EXPECT_NE(vertexOnly.error().message.find("binding 0"), std::string::npos) << vertexOnly.error().message;
    EXPECT_EQ(device.liveBindGroups(), 2u);
}

TEST_F(FakeDeviceTest, ABindGroupBufferNeedsTheUsageOfItsBindingsKind)
{
    const std::array<std::pair<BindingKind, BufferUsage>, 3> kinds = {
        {{BindingKind::UniformBuffer, BufferUsage::Uniform},
         {BindingKind::StorageBuffer, BufferUsage::Storage},
         {BindingKind::TexelBuffer, BufferUsage::Texel}}};
    for (const auto &[kind, needed] : kinds)
    {
        for (const auto &[otherKind, usage] : kinds)
        {
            SCOPED_TRACE(std::to_string(static_cast<int>(kind)) + ", " + std::to_string(static_cast<int>(usage)));
            const BufferHandle buffer = makeBuffer(1024, usage);
            const BoundResource resource = kind == BindingKind::TexelBuffer
                                               ? BoundResource(TexelBuffer{{buffer, 0, 16}})
                                               : BoundResource(BufferRange{buffer, 0, 16});
            const auto group = device.createBindGroup(
                BindGroupDescription{BindGroupLayout{{{0, kind}}}, {{0, resource}}});
            if (usage == needed)
            {
                EXPECT_TRUE(group.has_value());
            }
            else
            {
                ASSERT_FALSE(group.has_value());
                EXPECT_EQ(group.error().code, ngen::ErrorCode::InvalidArgument);
                EXPECT_NE(group.error().message.find("binding 0"), std::string::npos) << group.error().message;
            }
        }
    }
}

TEST_F(FakeDeviceTest, AStorageBuffersRangeOrWholeBufferIsAtMostKMaxStorageRange)
{
    const BindGroupLayout layout{{{2, BindingKind::StorageBuffer}}};
    const BufferHandle buffer = makeBuffer(kMaxStorageRange + 4, BufferUsage::Storage);
    const auto create = [&](const BoundResource &resource) {
        return device.createBindGroup(BindGroupDescription{layout, {{2, resource}}});
    };

    EXPECT_TRUE(create(BufferRange{buffer, 0, kMaxStorageRange}).has_value());
    EXPECT_TRUE(create(makeBuffer(kMaxStorageRange, BufferUsage::Storage)).has_value());
    for (const BoundResource &resource :
         {BoundResource(buffer), BoundResource(BufferRange{buffer, 0, kMaxStorageRange + 4})})
    {
        const auto group = create(resource);
        ASSERT_FALSE(group.has_value());
        EXPECT_EQ(group.error().code, ngen::ErrorCode::InvalidArgument);
        EXPECT_NE(group.error().message.find("binding 2"), std::string::npos) << group.error().message;
    }
}

TEST_F(FakeDeviceTest, ATexelBuffersRangeMustBeAlignedAndInsideItsBuffer)
{
    const BindGroupLayout layout{{{1, BindingKind::TexelBuffer}}};
    const BufferHandle buffer = makeBuffer(1024, BufferUsage::Texel);
    const auto create = [&](const uint64_t offset, const uint64_t size) {
        return device.createBindGroup(BindGroupDescription{layout, {{1, TexelBuffer{{buffer, offset, size}}}}});
    };

    EXPECT_TRUE(create(256, 768).has_value());
    for (const auto &[offset, size] : {std::pair<uint64_t, uint64_t>{16, 16}, {768, 272}})
    {
        SCOPED_TRACE(offset);
        const auto group = create(offset, size);
        ASSERT_FALSE(group.has_value());
        EXPECT_EQ(group.error().code, ngen::ErrorCode::InvalidArgument);
        EXPECT_NE(group.error().message.find("binding 1"), std::string::npos) << group.error().message;
    }
}

TEST_F(FakeDeviceTest, AGroupOverATexelBufferOfADestroyedBufferCannotBeMade)
{
    const BindGroupLayout layout{{{0, BindingKind::TexelBuffer}}};
    const BufferHandle buffer = makeBuffer(1024, BufferUsage::Texel);
    device.destroy(buffer);
    const auto group = device.createBindGroup(BindGroupDescription{layout, {{0, TexelBuffer{{buffer, 0, 16}}}}});
    ASSERT_FALSE(group.has_value());
    EXPECT_EQ(group.error().code, ngen::ErrorCode::InvalidArgument);
}

TEST_F(FakeDeviceTest, AGroupOverARangeOfADestroyedBufferIsRefusedByBindGroup)
{
    attach();
    const BindGroupLayout layout{{{0, BindingKind::UniformBuffer}}};
    GraphicsPipelineDescription description;
    description.vertex = {makeShader(), "main"};
    description.fragment = {makeShader(), "main"};
    description.groups[0] = layout;
    const auto pipeline = device.createPipeline(description);
    ASSERT_TRUE(pipeline.has_value());
    const BufferHandle buffer = makeBuffer(1024, BufferUsage::Uniform);
    const auto group = device.createBindGroup(BindGroupDescription{layout, {{0, BufferRange{buffer, 256, 16}}}});
    ASSERT_TRUE(group.has_value());
    device.destroy(buffer);

    CommandList *const commands = begin();
    ASSERT_NE(commands, nullptr);
    commands->beginRendering(ColorTarget{});
    commands->bindPipeline(*pipeline);
    EXPECT_EQ(errorCount(), 0u);
    commands->bindGroup(BindingSlot::Frame, *group);
    ASSERT_EQ(errorCount(), 1u);
    EXPECT_NE(messages.back().text.find("destroyed"), std::string::npos) << messages.back().text;
    commands->endRendering();
    ASSERT_TRUE(device.endFrame().has_value());
    for (const RecordedCommand &command : device.frames().back())
    {
        EXPECT_FALSE(std::holds_alternative<BindGroupCommand>(command));
    }
}

TEST_F(FakeDeviceTest, ARenderTargetsDescriptionIsGivenUntilItIsDestroyedAndItCannotBeWritten)
{
    TextureDescription description{8, 4, TextureFormat::R16G16B16A16Float};
    description.renderTarget = true;
    description.sampleCount = 4;
    const auto texture = device.createTexture(description);
    ASSERT_TRUE(texture.has_value()) << texture.error().message;

    const auto found = device.textureDescription(*texture);
    ASSERT_TRUE(found.has_value());
    EXPECT_EQ(found->width, 8u);
    EXPECT_EQ(found->height, 4u);
    EXPECT_EQ(found->format, TextureFormat::R16G16B16A16Float);
    EXPECT_TRUE(found->renderTarget);
    EXPECT_EQ(found->sampleCount, 4u);

    attach();
    ASSERT_NE(begin(), nullptr);
    ASSERT_TRUE(device.endFrame().has_value());
    const auto written = device.writeTexture(*texture, std::vector<std::byte>(textureBytes(description)));
    ASSERT_FALSE(written.has_value());
    EXPECT_EQ(written.error().code, ngen::ErrorCode::InvalidArgument);
    EXPECT_NE(written.error().message.find("render target"), std::string::npos) << written.error().message;
    // A refused write changes nothing: the frame is not waited for.
    EXPECT_EQ(device.framesFinished(), 0u);

    device.destroy(*texture);
    EXPECT_FALSE(device.textureDescription(*texture).has_value());
    EXPECT_FALSE(device.textureDescription(TextureHandle{}).has_value());
}

TEST_F(FakeDeviceTest, ItDrawsToTexturesOfEveryValidSampleCount)
{
    for (const uint32_t samples : {1u, 2u, 4u, 8u})
    {
        TextureDescription description{4, 4, TextureFormat::Depth};
        description.renderTarget = true;
        description.sampleCount = samples;
        EXPECT_TRUE(device.createTexture(description).has_value()) << samples;
    }
}

namespace
{
    // Render target textures: a colour one and a Depth one of its size, and a material group sampling the colour one.
    class FakeDeviceRenderToTextureTest : public FakeDeviceBindGroupTest
    {
    protected:
        FakeDeviceRenderToTextureTest()
        {
            color = makeRenderTarget(TextureFormat::R16G16B16A16Float);
            depth = makeRenderTarget(TextureFormat::Depth);
            const auto created =
                device.createBindGroup(BindGroupDescription{textureAndSampler(), {{0, color}, {1, sampler}}});
            EXPECT_TRUE(created.has_value()) << (created.has_value() ? "" : created.error().message);
            sampling = created.value_or(BindGroupHandle{});
            GraphicsPipelineDescription description = materialPipeline();
            description.pushConstantSize = 0;
            samplingPipeline = makePipeline(description);
            attach();
        }

        TextureHandle makeRenderTarget(const TextureFormat format, const uint32_t width = 64, const uint32_t height = 32,
                                       const uint32_t sampleCount = 1)
        {
            TextureDescription description{width, height, format};
            description.renderTarget = true;
            description.sampleCount = sampleCount;
            const auto created = device.createTexture(description);
            EXPECT_TRUE(created.has_value()) << (created.has_value() ? "" : created.error().message);
            return created.value_or(TextureHandle{});
        }

        static ColorTarget colorTo(const TextureHandle target)
        {
            ColorTarget to;
            to.texture = target;
            return to;
        }

        static DepthTarget depthTo(const TextureHandle target)
        {
            DepthTarget to;
            to.texture = target;
            return to;
        }

        // A swap chain pass that draws with the group sampling the colour texture.
        void sample(CommandList &commands) const
        {
            commands.beginRendering(ColorTarget{});
            commands.bindPipeline(samplingPipeline);
            commands.bindGroup(BindingSlot::Material, sampling);
            commands.draw(3);
            commands.endRendering();
        }

        // What sample records in a frame that has not yet drawn to the swap chain.
        std::vector<RecordedCommand> sampled() const
        {
            return {Barrier{SwapChainImage{}, ResourceState::Undefined, ResourceState::ColorAttachment},
                    BeginRenderingCommand{ColorTarget{}},
                    BindPipelineCommand{samplingPipeline},
                    BindGroupCommand{BindingSlot::Material, sampling},
                    DrawCommand{3, 1, 0, 0},
                    EndRenderingCommand{}};
        }

        TextureHandle color;
        TextureHandle depth;
        BindGroupHandle sampling;
        PipelineHandle samplingPipeline;
    };
} // namespace

TEST_F(FakeDeviceRenderToTextureTest, AFrameThatDrawsToATextureAndSamplesItRecordsEveryCommandWithItsArguments)
{
    CommandList *const commands = begin();
    ASSERT_NE(commands, nullptr);
    commands->beginRendering(colorTo(color));
    commands->endRendering();
    commands->barrier({color, ResourceState::ColorAttachment, ResourceState::ShaderRead});
    sample(*commands);
    ASSERT_TRUE(device.endFrame().has_value());

    std::vector<RecordedCommand> expected{
        Barrier{color, ResourceState::ShaderRead, ResourceState::ColorAttachment},
        BeginRenderingCommand{colorTo(color)},
        EndRenderingCommand{},
        Barrier{color, ResourceState::ColorAttachment, ResourceState::ShaderRead},
    };
    std::ranges::copy(sampled(), std::back_inserter(expected));
    ASSERT_EQ(device.frames().size(), 1u);
    EXPECT_EQ(device.frames()[0], expected);
    EXPECT_TRUE(messages.empty());
}

TEST_F(FakeDeviceRenderToTextureTest, BindGroupOfATextureStillDrawnToRecordsNothingAndSendsOneErrorNamingItsBinding)
{
    CommandList *const commands = begin();
    ASSERT_NE(commands, nullptr);
    commands->beginRendering(colorTo(color));
    commands->endRendering();
    commands->beginRendering(ColorTarget{});
    commands->bindPipeline(samplingPipeline);
    commands->bindGroup(BindingSlot::Material, sampling);
    commands->endRendering();
    ASSERT_TRUE(device.endFrame().has_value());

    const std::vector<RecordedCommand> expected{
        Barrier{color, ResourceState::ShaderRead, ResourceState::ColorAttachment},
        BeginRenderingCommand{colorTo(color)},
        EndRenderingCommand{},
        Barrier{SwapChainImage{}, ResourceState::Undefined, ResourceState::ColorAttachment},
        BeginRenderingCommand{ColorTarget{}},
        BindPipelineCommand{samplingPipeline},
        EndRenderingCommand{},
    };
    EXPECT_EQ(device.frames().at(0), expected);
    ASSERT_EQ(messages.size(), 1u);
    EXPECT_EQ(messages[0].severity, Severity::Error);
    EXPECT_EQ(messages[0].text, "bindGroup: binding 0's texture is drawn to in this frame and not back in ShaderRead");
}

TEST_F(FakeDeviceRenderToTextureTest, TheNextFrameSamplesATextureWithNoBarrierHoweverTheFrameBeforeEnded)
{
    enum class LeftIn
    {
        ShaderRead,
        ColorAttachment,
        FailedEndFrame,
    };
    for (const LeftIn leftIn : {LeftIn::ShaderRead, LeftIn::ColorAttachment, LeftIn::FailedEndFrame})
    {
        SCOPED_TRACE(static_cast<int>(leftIn));
        CommandList *const drawing = begin();
        ASSERT_NE(drawing, nullptr);
        drawing->beginRendering(colorTo(color));
        drawing->endRendering();
        if (leftIn == LeftIn::ShaderRead)
        {
            drawing->barrier({color, ResourceState::ColorAttachment, ResourceState::ShaderRead});
        }
        if (leftIn == LeftIn::FailedEndFrame)
        {
            device.failNextEndFrame(ngen::makeError(ngen::ErrorCode::Internal, "endFrame failed"));
        }
        EXPECT_EQ(device.endFrame().has_value(), leftIn != LeftIn::FailedEndFrame);

        CommandList *const next = begin();
        ASSERT_NE(next, nullptr);
        sample(*next);
        ASSERT_TRUE(device.endFrame().has_value());
        EXPECT_EQ(device.frames().back(), sampled());
        EXPECT_TRUE(messages.empty());
    }
}

TEST_F(FakeDeviceRenderToTextureTest, APassToAColorAndADepthTextureRecordsBothMovesColourFirstThenTheCommand)
{
    CommandList *const commands = begin();
    ASSERT_NE(commands, nullptr);
    const DepthTarget depthTarget = depthTo(depth);
    commands->beginRendering(colorTo(color), &depthTarget);
    commands->endRendering();
    ASSERT_TRUE(device.endFrame().has_value());

    const std::vector<RecordedCommand> expected{
        Barrier{color, ResourceState::ShaderRead, ResourceState::ColorAttachment},
        Barrier{depth, ResourceState::ShaderRead, ResourceState::DepthAttachment},
        BeginRenderingCommand{colorTo(color), depthTarget},
        EndRenderingCommand{},
    };
    EXPECT_EQ(device.frames().at(0), expected);
    EXPECT_TRUE(messages.empty());
}

TEST_F(FakeDeviceRenderToTextureTest, BeginRenderingToTexturesAPassCannotDrawToRecordsNothingAndSendsOneErrorEach)
{
    const TextureHandle taller = makeRenderTarget(TextureFormat::Depth, 64, 64);
    const TextureHandle multisampled = makeRenderTarget(TextureFormat::Depth, 64, 32, 4);
    const TextureHandle destroyed = makeRenderTarget(TextureFormat::R16G16B16A16Float);
    device.destroy(destroyed);

    struct Case
    {
        const char *name;
        TextureHandle color;
        std::optional<TextureHandle> depth;
    };
    const std::vector<Case> cases = {
        {"colour an ordinary texture", texture, std::nullopt},
        {"colour a Depth texture", depth, std::nullopt},
        {"depth a colour texture", color, color},
        {"a texture with the swap chain's depth", color, TextureHandle{}},
        {"the swap chain with a Depth texture", TextureHandle{}, depth},
        {"textures of different heights", color, taller},
        {"textures of different sample counts", color, multisampled},
        {"colour a destroyed texture", destroyed, std::nullopt},
    };
    CommandList *const commands = begin();
    ASSERT_NE(commands, nullptr);
    for (const Case &refused : cases)
    {
        SCOPED_TRACE(refused.name);
        messages.clear();
        const DepthTarget depthTarget = depthTo(refused.depth.value_or(TextureHandle{}));
        commands->beginRendering(colorTo(refused.color), refused.depth ? &depthTarget : nullptr);
        EXPECT_EQ(messages.size(), 1u);
        EXPECT_EQ(errorCount(), 1u);
    }
    ASSERT_TRUE(device.endFrame().has_value());
    EXPECT_TRUE(device.frames().at(0).empty());
}

TEST_F(FakeDeviceRenderToTextureTest, BarriersATextureNeverTakesRecordNothingAndSendOneErrorEach)
{
    CommandList *const commands = begin();
    ASSERT_NE(commands, nullptr);
    for (const Barrier &refused : {Barrier{color, ResourceState::ShaderRead, ResourceState::DepthAttachment},
                                   Barrier{color, ResourceState::ShaderRead, ResourceState::Present},
                                   Barrier{texture, ResourceState::ShaderRead, ResourceState::ColorAttachment}})
    {
        messages.clear();
        commands->barrier(refused);
        EXPECT_EQ(messages.size(), 1u);
        EXPECT_EQ(errorCount(), 1u);
    }
    ASSERT_TRUE(device.endFrame().has_value());
    EXPECT_TRUE(device.frames().at(0).empty());
}

TEST_F(FakeDeviceRenderToTextureTest, APipelineMadeForTheSwapChainIsRefusedInAPassToATexture)
{
    CommandList *const commands = begin();
    ASSERT_NE(commands, nullptr);
    commands->beginRendering(colorTo(color));
    commands->bindPipeline(samplingPipeline);
    commands->endRendering();
    ASSERT_TRUE(device.endFrame().has_value());

    const std::vector<RecordedCommand> expected{
        Barrier{color, ResourceState::ShaderRead, ResourceState::ColorAttachment},
        BeginRenderingCommand{colorTo(color)},
        EndRenderingCommand{},
    };
    EXPECT_EQ(device.frames().at(0), expected);
    EXPECT_EQ(messages.size(), 1u);
    EXPECT_EQ(errorCount(), 1u);
}
