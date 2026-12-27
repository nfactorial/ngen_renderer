// Spec: rhi-vulkan. Behaviour changes go through it.
// Real Vulkan with validation on and WindowSupport::Expected, presenting to a real SDL window.
#include "command_list.h"
#include "render_pass_cache.h"
#include "surface.h"
#include "swap_chain.h"
#include "test_support.h"
#include "vulkan_context.h"
#include "vulkan_device_test_access.h"

#include <ngen/platform/sdl_window.h>
#include <ngen/rhi/fake_device.h>
#include <ngen/rhi/vulkan/vulkan_device.h>

#include <gtest/gtest.h>

#include <vk_mem_alloc.h>

#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <optional>
#include <span>
#include <string>
#include <vector>

using namespace ngen::rhi;
using namespace ngen::rhi::vulkan;
using ngen::ErrorCode;
using ngen::platform::PixelSize;
using ngen::platform::SdlWindow;
using ngen::platform::WindowEvent;
using test_support::MessageLog;

namespace
{
    // SDL with its real video driver, a 640 x 480 window, and a presenting device with the test pipeline and
    // a triangle's vertex buffer.
    class VulkanDeviceWindowTest : public ::testing::Test
    {
    protected:
        // sampleCount is the device's; the tests that say nothing of it use one sample.
        explicit VulkanDeviceWindowTest(const uint32_t sampleCount = 1) : sampleCount_(sampleCount)
        {
        }

        void SetUp() override
        {
            ASSERT_TRUE(SDL_Init(SDL_INIT_VIDEO)) << SDL_GetError();
            auto window = SdlWindow::create({"ngen_rhi_vulkan window test", 640, 480});
            ASSERT_TRUE(window.has_value()) << window.error().message;
            window_ = std::move(*window);

            auto device = VulkanDevice::create(
                DeviceDescription{"ngen_rhi_vulkan_tests", true, log_.sink(), sampleCount_}, WindowSupport::Expected);
            ASSERT_TRUE(device.has_value()) << device.error().message;
            device_ = std::move(*device);

            const auto handles = window_->nativeWindow();
            ASSERT_TRUE(handles.has_value()) << handles.error().message;
            const auto attached = device_->attachWindow(*handles, window_->pixelSize());
            ASSERT_TRUE(attached.has_value()) << attached.error().message;

            const auto buffer = device_->createBuffer({1024, BufferUsage::Vertex});
            ASSERT_TRUE(buffer.has_value()) << buffer.error().message;
            buffer_ = *buffer;
            ASSERT_TRUE(device_->writeBuffer(buffer_, 0, test_support::triangleVertices()).has_value());

            const std::vector<std::byte> code = test_support::loadTestShader("test_triangle");
            const auto shader = device_->createShader({code});
            ASSERT_TRUE(shader.has_value()) << shader.error().message;
            const auto pipeline = device_->createPipeline(test_support::testPipelineDescription(*shader));
            ASSERT_TRUE(pipeline.has_value()) << pipeline.error().message;
            pipeline_ = *pipeline;

            // The pipeline keeps its own copy of the bytecode, so the shader can go at once.
            device_->destroy(*shader);
        }

        void TearDown() override
        {
            device_.reset();
            window_.reset();
            SDL_Quit();
        }

        // Hands every pending SDL event to the window and returns the window events they became.
        std::vector<WindowEvent> pumpEvents() const
        {
            SDL_Event event;
            while (SDL_PollEvent(&event))
            {
                window_->handleEvent(event);
            }
            std::vector<WindowEvent> events;
            window_->pollEvents(events);
            return events;
        }

        // Presents count frames, each clearing the image and drawing the triangle. With an expected size,
        // each frame must be presented at it (swapChainSize() after its beginFrame).
        ::testing::AssertionResult presentFrames(const int count,
                                                 const std::optional<PixelSize> expectedSize = std::nullopt) const
        {
            for (int i = 0; i < count; ++i)
            {
                (void)pumpEvents();
                const auto frame = device_->beginFrame();
                if (!frame.has_value())
                {
                    return ::testing::AssertionFailure() << "beginFrame failed: " << frame.error().message;
                }
                if (*frame == nullptr)
                {
                    return ::testing::AssertionFailure() << "beginFrame returned no command list for frame " << i;
                }
                if (const PixelSize size = device_->swapChainSize(); expectedSize.has_value() && size != *expectedSize)
                {
                    (void)device_->endFrame();
                    return ::testing::AssertionFailure()
                           << "frame " << i << " presents at " << size.width << " x " << size.height << ", not "
                           << expectedSize->width << " x " << expectedSize->height;
                }
                // The desktop test machine reports no pre-rotation.
                if (device_->swapChainTransform() != SurfaceTransform::Identity ||
                    device_->swapChainWindowSize() != device_->swapChainSize())
                {
                    (void)device_->endFrame();
                    return ::testing::AssertionFailure() << "frame " << i << " has a transform or a rotated size";
                }
                CommandList &commands = **frame;
                commands.beginRendering(ColorTarget{LoadOp::Clear, StoreOp::Store, {0.1f, 0.2f, 0.3f, 1.0f}});
                commands.bindPipeline(pipeline_);
                commands.bindVertexBuffer(0, buffer_);
                commands.draw(3);
                commands.endRendering();
                if (const auto ended = device_->endFrame(); !ended.has_value())
                {
                    return ::testing::AssertionFailure() << "endFrame failed: " << ended.error().message;
                }
            }
            return ::testing::AssertionSuccess();
        }

        // The window's pixel size for a size in window coordinates.
        PixelSize pixelsFor(const int width, const int height) const
        {
            const float density = SDL_GetWindowPixelDensity(window_->sdlWindow());
            return PixelSize{static_cast<uint32_t>(std::lround(static_cast<float>(width) * density)),
                             static_cast<uint32_t>(std::lround(static_cast<float>(height) * density))};
        }

        // Resizes the window and forwards the event to the device, which applies it at the next beginFrame.
        void resizeWindow(const int width, const int height) const
        {
            ASSERT_TRUE(SDL_SetWindowSize(window_->sdlWindow(), width, height)) << SDL_GetError();
            (void)SDL_SyncWindow(window_->sdlWindow());
            bool resized = false;
            for (const WindowEvent &event : pumpEvents())
            {
                if (event.kind == WindowEvent::Kind::Resized)
                {
                    device_->onResized(event.size);
                    resized = true;
                }
            }
            ASSERT_TRUE(resized) << "SDL delivered no resize event";
            ASSERT_EQ(window_->pixelSize(), pixelsFor(width, height));
        }

        const uint32_t sampleCount_;
        MessageLog log_;
        std::unique_ptr<SdlWindow> window_;
        std::unique_ptr<Device> device_;
        BufferHandle buffer_;
        PipelineHandle pipeline_;
    };
} // namespace

// Acceptance (window test): present 3 frames at 640 x 480, resize to 800 x 600 and present 3 at that size,
// suspend (beginFrame returns nullptr), resume and present 3 more, with no Warning or Error.
TEST_F(VulkanDeviceWindowTest, PresentsAcrossAResizeAndASuspension)
{
    ASSERT_TRUE(presentFrames(3, pixelsFor(640, 480)));

    ASSERT_NO_FATAL_FAILURE(resizeWindow(800, 600));
    ASSERT_TRUE(presentFrames(3, pixelsFor(800, 600)));

    device_->onSuspended();
    const auto suspended = device_->beginFrame();
    ASSERT_TRUE(suspended.has_value()) << suspended.error().message;
    EXPECT_EQ(*suspended, nullptr);
    EXPECT_EQ(device_->swapChainSize(), (PixelSize{0, 0}));
    EXPECT_EQ(device_->swapChainTransform(), SurfaceTransform::Identity);
    EXPECT_EQ(device_->swapChainWindowSize(), (PixelSize{0, 0}));

    const auto handles = window_->nativeWindow();
    ASSERT_TRUE(handles.has_value()) << handles.error().message;
    const auto resumed = device_->onResumed(*handles, window_->pixelSize());
    ASSERT_TRUE(resumed.has_value()) << resumed.error().message;
    ASSERT_TRUE(presentFrames(3, pixelsFor(800, 600)));

    device_.reset();
    EXPECT_EQ(log_.problems(), "");
}

TEST_F(VulkanDeviceWindowTest, AZeroSizeHasNoSwapChainUntilTheFirstNonZeroSize)
{
    ASSERT_TRUE(presentFrames(1));

    device_->onResized({0, 0});
    const auto minimised = device_->beginFrame();
    ASSERT_TRUE(minimised.has_value()) << minimised.error().message;
    EXPECT_EQ(*minimised, nullptr);
    EXPECT_EQ(device_->swapChainSize(), (PixelSize{0, 0}));
    EXPECT_EQ(device_->swapChainTransform(), SurfaceTransform::Identity);
    EXPECT_EQ(device_->swapChainWindowSize(), (PixelSize{0, 0}));

    device_->onResized(window_->pixelSize());
    ASSERT_TRUE(presentFrames(2));
    EXPECT_EQ(device_->swapChainSize(), window_->pixelSize());

    device_.reset();
    EXPECT_EQ(log_.problems(), "");
}

TEST_F(VulkanDeviceWindowTest, ASecondAttachWindowIsInvalidArgument)
{
    const auto handles = window_->nativeWindow();
    ASSERT_TRUE(handles.has_value());
    const auto again = device_->attachWindow(*handles, window_->pixelSize());
    ASSERT_FALSE(again.has_value());
    EXPECT_EQ(again.error().code, ErrorCode::InvalidArgument);
}

TEST_F(VulkanDeviceWindowTest, AWindowKindThePlatformDoesNotUseIsUnsupported)
{
    // A device holds one swap chain, so a fresh device is attached to the wrong kind of window.
    const MessageLog log;
    auto device = VulkanDevice::create(DeviceDescription{"ngen_rhi_vulkan_tests", true, log.sink()},
                                       WindowSupport::Expected);
    ASSERT_TRUE(device.has_value()) << device.error().message;
#if defined(_WIN32)
    const ngen::platform::NativeWindow wrongKind = ngen::platform::AppleHandles{nullptr};
#else
    const ngen::platform::NativeWindow wrongKind = ngen::platform::Win32Handles{nullptr, nullptr};
#endif
    const auto attached = (*device)->attachWindow(wrongKind, {640, 480});
    ASSERT_FALSE(attached.has_value());
    EXPECT_EQ(attached.error().code, ErrorCode::Unsupported);
    EXPECT_EQ((*device)->beginFrame().value_or(nullptr), nullptr);
    device->reset();
    EXPECT_EQ(log.problems(), "");
}

TEST_F(VulkanDeviceWindowTest, ResourcesDestroyedDuringAFrameLiveUntilItFinishes)
{
    // A second buffer and pipeline, used by a frame and destroyed while it is recorded: validation reports
    // any destruction while the GPU still uses them.
    const auto buffer = device_->createBuffer({256, BufferUsage::Vertex});
    ASSERT_TRUE(buffer.has_value());
    ASSERT_TRUE(device_->writeBuffer(*buffer, 0, test_support::triangleVertices()).has_value());
    const std::vector<std::byte> code = test_support::loadTestShader("test_triangle");
    const auto shader = device_->createShader({code});
    ASSERT_TRUE(shader.has_value());
    const auto pipeline = device_->createPipeline(test_support::testPipelineDescription(*shader));
    ASSERT_TRUE(pipeline.has_value());

    const auto frame = device_->beginFrame();
    ASSERT_TRUE(frame.has_value() && *frame != nullptr);
    CommandList &commands = **frame;
    commands.beginRendering(ColorTarget{});
    commands.bindPipeline(*pipeline);
    commands.bindVertexBuffer(0, *buffer);
    device_->destroy(*pipeline);
    device_->destroy(*buffer);
    device_->destroy(*shader);
    commands.draw(3);
    commands.endRendering();
    ASSERT_TRUE(device_->endFrame().has_value());

    // The handles are stale at once.
    const auto written = device_->writeBuffer(*buffer, 0, test_support::triangleVertices());
    ASSERT_FALSE(written.has_value());
    EXPECT_EQ(written.error().code, ErrorCode::InvalidArgument);

    ASSERT_TRUE(presentFrames(4));
    device_.reset();
    EXPECT_EQ(log_.problems(), "");
}

TEST_F(VulkanDeviceWindowTest, MisuseIsSkippedWithOneErrorMessageEach)
{
    const auto uniform = device_->createBuffer({256, BufferUsage::Uniform});
    ASSERT_TRUE(uniform.has_value());
    const auto stale = device_->createBuffer({256, BufferUsage::Vertex});
    ASSERT_TRUE(stale.has_value());
    device_->destroy(*stale);

    const auto frame = device_->beginFrame();
    ASSERT_TRUE(frame.has_value() && *frame != nullptr);
    CommandList &commands = **frame;

    // Each step is misuse that must be skipped with exactly one Error message (and nothing from validation).
    const auto expectOneError = [this](const char *const what) {
        ASSERT_EQ(log_.messages().size(), 1u) << what << ":\n" << log_.problems();
        EXPECT_EQ(log_.messages()[0].severity, Severity::Error) << what;
        log_.clear();
    };

    const auto again = device_->beginFrame();
    ASSERT_FALSE(again.has_value());
    EXPECT_EQ(again.error().code, ErrorCode::InvalidArgument);
    expectOneError("beginFrame while recording");

    commands.draw(3);
    expectOneError("draw outside rendering");
    commands.bindPipeline(pipeline_);
    expectOneError("bindPipeline outside rendering");
    commands.bindVertexBuffer(0, buffer_);
    expectOneError("bindVertexBuffer outside rendering");
    commands.endRendering();
    expectOneError("endRendering while not rendering");

    // Viewport and scissor may be set anywhere in a frame.
    commands.setViewport(0, 0, 100, 100);
    commands.setScissor(0, 0, 100, 100);
    EXPECT_TRUE(log_.messages().empty()) << log_.problems();

    commands.beginRendering(ColorTarget{});
    commands.beginRendering(ColorTarget{});
    expectOneError("beginRendering while rendering");
    commands.draw(3);
    expectOneError("draw with no pipeline bound");
    commands.bindPipeline(PipelineHandle{});
    expectOneError("bindPipeline with a null handle");
    commands.bindPipeline(pipeline_);
    commands.draw(3);
    expectOneError("draw with the pipeline's binding unbound");
    commands.bindVertexBuffer(0, *uniform);
    expectOneError("bindVertexBuffer without BufferUsage::Vertex");
    commands.bindVertexBuffer(0, buffer_, 1024);
    expectOneError("bindVertexBuffer at an offset past the buffer");
    commands.bindVertexBuffer(0, *stale);
    expectOneError("bindVertexBuffer with a stale handle");
    commands.bindVertexBuffer(kMaxVertexBindings, buffer_);
    expectOneError("bindVertexBuffer at kMaxVertexBindings");
    commands.bindVertexBuffer(0, buffer_);
    commands.draw(3);
    EXPECT_TRUE(log_.messages().empty()) << log_.problems();

    // Rendering left open is reported, and the frame is still submitted.
    const auto ended = device_->endFrame();
    ASSERT_TRUE(ended.has_value()) << ended.error().message;
    expectOneError("endFrame with rendering open");

    commands.draw(3);
    expectOneError("draw after endFrame");

    ASSERT_TRUE(presentFrames(3));
    device_.reset();
    EXPECT_EQ(log_.problems(), "");
}

TEST_F(VulkanDeviceWindowTest, LoadAndFramesWithoutRenderingPresentCleanly)
{
    // A first pass loading the image while it is Undefined, then a second pass loading the first's result.
    for (int i = 0; i < 4; ++i)
    {
        const auto frame = device_->beginFrame();
        ASSERT_TRUE(frame.has_value() && *frame != nullptr);
        CommandList &commands = **frame;
        commands.beginRendering(ColorTarget{LoadOp::Load, StoreOp::Store});
        commands.endRendering();
        commands.beginRendering(ColorTarget{LoadOp::Load, StoreOp::DontCare});
        commands.bindPipeline(pipeline_);
        commands.bindVertexBuffer(0, buffer_);
        commands.draw(3);
        commands.endRendering();
        ASSERT_TRUE(device_->endFrame().has_value());
    }

    // A new swap chain's fresh images, presented by frames that record no pass at all.
    device_->onResized({0, 0});
    ASSERT_EQ(device_->beginFrame().value_or(nullptr), nullptr);
    device_->onResized(window_->pixelSize());
    for (int i = 0; i < 4; ++i)
    {
        const auto frame = device_->beginFrame();
        ASSERT_TRUE(frame.has_value() && *frame != nullptr);
        ASSERT_TRUE(device_->endFrame().has_value());
    }
    ASSERT_TRUE(presentFrames(2));
    device_.reset();
    EXPECT_EQ(log_.problems(), "");
}

// Acceptance (window test): an Alpha-blended pipeline draws in a Load pass after a Clear pass with no Warning or
// Error. Validation is on, so a blend state the format cannot do would be reported.
TEST_F(VulkanDeviceWindowTest, AnAlphaBlendedPipelineDrawsInALoadPassAfterAClearPass)
{
    const std::vector<std::byte> code = test_support::loadTestShader("test_triangle");
    const auto shader = device_->createShader({code});
    ASSERT_TRUE(shader.has_value()) << shader.error().message;
    GraphicsPipelineDescription description = test_support::testPipelineDescription(*shader);
    description.blend = BlendMode::Alpha;
    const auto blended = device_->createPipeline(description);
    ASSERT_TRUE(blended.has_value()) << blended.error().message;

    for (int i = 0; i < 3; ++i)
    {
        const auto frame = device_->beginFrame();
        ASSERT_TRUE(frame.has_value() && *frame != nullptr);
        CommandList &commands = **frame;
        commands.beginRendering(ColorTarget{LoadOp::Clear, StoreOp::Store, {0.1f, 0.2f, 0.3f, 1.0f}});
        commands.endRendering();
        commands.beginRendering(ColorTarget{LoadOp::Load, StoreOp::Store});
        commands.bindPipeline(*blended);
        commands.bindVertexBuffer(0, buffer_);
        commands.draw(3);
        commands.endRendering();
        ASSERT_TRUE(device_->endFrame().has_value());
    }
    device_->destroy(*blended);
    device_->destroy(*shader);
    device_.reset();
    EXPECT_EQ(log_.problems(), "");
}

// Acceptance (window test): a pipeline drawing a quad from 4 vertices and 6 Uint16 indices with drawIndexed(6)
// renders 3 frames with no Warning or Error. Validation is on, so a buffer without the index usage bit would be
// reported.
TEST_F(VulkanDeviceWindowTest, AnIndexedQuadDrawsInThreePresentedFramesWithNoValidationMessages)
{
    const float positions[] = {-0.5f, -0.5f, 0.0f, 0.5f, -0.5f, 0.0f, -0.5f, 0.5f, 0.0f, 0.5f, 0.5f, 0.0f};
    const uint16_t indices[] = {0, 1, 2, 2, 1, 3};
    const auto vertices = device_->createBuffer({sizeof(positions), BufferUsage::Vertex});
    ASSERT_TRUE(vertices.has_value()) << vertices.error().message;
    ASSERT_TRUE(device_->writeBuffer(*vertices, 0, std::as_bytes(std::span(positions))).has_value());
    const auto indexBuffer = device_->createBuffer({sizeof(indices), BufferUsage::Index});
    ASSERT_TRUE(indexBuffer.has_value()) << indexBuffer.error().message;
    ASSERT_TRUE(device_->writeBuffer(*indexBuffer, 0, std::as_bytes(std::span(indices))).has_value());

    for (int i = 0; i < 3; ++i)
    {
        (void)pumpEvents();
        const auto frame = device_->beginFrame();
        ASSERT_TRUE(frame.has_value() && *frame != nullptr);
        CommandList &commands = **frame;
        commands.beginRendering(ColorTarget{LoadOp::Clear, StoreOp::Store, {0.1f, 0.2f, 0.3f, 1.0f}});
        commands.bindPipeline(pipeline_);
        commands.bindVertexBuffer(0, *vertices);
        commands.bindIndexBuffer(*indexBuffer, IndexType::Uint16);
        commands.drawIndexed(6);
        commands.endRendering();
        ASSERT_TRUE(device_->endFrame().has_value());
    }
    EXPECT_TRUE(log_.messages().empty()) << log_.problems();

    device_.reset();
    EXPECT_EQ(log_.problems(), "");
}

TEST_F(VulkanDeviceWindowTest, IndexedMisuseIsSkippedWithOneErrorMessageEach)
{
    const auto indices = device_->createBuffer({64, BufferUsage::Index});
    ASSERT_TRUE(indices.has_value());

    const auto frame = device_->beginFrame();
    ASSERT_TRUE(frame.has_value() && *frame != nullptr);
    CommandList &commands = **frame;
    const auto expectOneError = [this](const char *const what) {
        ASSERT_EQ(log_.messages().size(), 1u) << what << ":\n" << log_.problems();
        EXPECT_EQ(log_.messages()[0].severity, Severity::Error) << what;
        log_.clear();
    };

    commands.bindIndexBuffer(*indices, IndexType::Uint16);
    expectOneError("bindIndexBuffer outside rendering");
    commands.drawIndexed(6);
    expectOneError("drawIndexed outside rendering");

    commands.beginRendering(ColorTarget{});
    commands.bindIndexBuffer(*indices, IndexType::Uint16);
    commands.drawIndexed(6);
    expectOneError("drawIndexed with no pipeline bound");
    commands.bindPipeline(pipeline_);
    commands.bindIndexBuffer(*indices, IndexType::Uint16);
    commands.drawIndexed(6);
    expectOneError("drawIndexed with the pipeline's binding unbound");
    commands.bindVertexBuffer(0, buffer_);
    commands.bindIndexBuffer(buffer_, IndexType::Uint16);
    expectOneError("bindIndexBuffer without BufferUsage::Index");
    commands.bindIndexBuffer(*indices, IndexType::Uint32, 2);
    expectOneError("bindIndexBuffer at an offset that is not a multiple of the index size");
    commands.bindIndexBuffer(*indices, IndexType::Uint16, 64);
    expectOneError("bindIndexBuffer at an offset past the buffer");
    commands.endRendering();
    commands.beginRendering(ColorTarget{});
    commands.drawIndexed(6);
    expectOneError("drawIndexed after a new pass cleared the index buffer");
    commands.endRendering();

    ASSERT_TRUE(device_->endFrame().has_value());
    ASSERT_TRUE(presentFrames(3));
    device_.reset();
    EXPECT_EQ(log_.problems(), "");
}

TEST_F(VulkanDeviceWindowTest, TheDestructorFreesResourcesRetiredByFramesStillInFlight)
{
    const auto buffer = device_->createBuffer({256, BufferUsage::Vertex});
    ASSERT_TRUE(buffer.has_value());
    ASSERT_TRUE(device_->writeBuffer(*buffer, 0, test_support::triangleVertices()).has_value());

    const auto frame = device_->beginFrame();
    ASSERT_TRUE(frame.has_value() && *frame != nullptr);
    CommandList &commands = **frame;
    commands.beginRendering(ColorTarget{});
    commands.bindPipeline(pipeline_);
    commands.bindVertexBuffer(0, *buffer);
    commands.draw(3);
    commands.endRendering();
    device_->destroy(*buffer);
    device_->destroy(pipeline_);
    ASSERT_TRUE(device_->endFrame().has_value());

    // Validation reports any object the device leaves behind, and VMA any allocation.
    device_.reset();
    EXPECT_EQ(log_.problems(), "");
}

TEST_F(VulkanDeviceWindowTest, SuspendingWhileRecordingTakesEffectAfterEndFrame)
{
    const auto frame = device_->beginFrame();
    ASSERT_TRUE(frame.has_value() && *frame != nullptr);
    (*frame)->beginRendering(ColorTarget{});
    device_->onSuspended();
    (*frame)->bindPipeline(pipeline_);
    (*frame)->bindVertexBuffer(0, buffer_);
    (*frame)->draw(3);
    (*frame)->endRendering();

    // The surface is replaced only between frames.
    const auto handles = window_->nativeWindow();
    ASSERT_TRUE(handles.has_value());
    const auto early = device_->onResumed(*handles, window_->pixelSize());
    ASSERT_FALSE(early.has_value());
    EXPECT_EQ(early.error().code, ErrorCode::InvalidArgument);
    ASSERT_EQ(log_.messages().size(), 1u) << log_.problems();
    log_.clear();

    ASSERT_TRUE(device_->endFrame().has_value());
    const auto suspended = device_->beginFrame();
    ASSERT_TRUE(suspended.has_value());
    EXPECT_EQ(*suspended, nullptr);
    EXPECT_EQ(device_->swapChainSize(), (PixelSize{0, 0}));
    EXPECT_EQ(device_->swapChainTransform(), SurfaceTransform::Identity);
    EXPECT_EQ(device_->swapChainWindowSize(), (PixelSize{0, 0}));

    ASSERT_TRUE(device_->onResumed(*handles, window_->pixelSize()).has_value());
    ASSERT_TRUE(presentFrames(2));
    device_.reset();
    EXPECT_EQ(log_.problems(), "");
}

TEST_F(VulkanDeviceWindowTest, EachPassStartsWithTheFullImageAsViewportAndScissor)
{
    const auto frame = device_->beginFrame();
    ASSERT_TRUE(frame.has_value() && *frame != nullptr);
    CommandList &commands = **frame;
    const auto &recorded = static_cast<const VulkanCommandList &>(commands);
    const PixelSize size = device_->swapChainSize();
    const auto expectFullImage = [&](const char *const when) {
        EXPECT_EQ(recorded.viewport().x, 0.0f) << when;
        EXPECT_EQ(recorded.viewport().y, 0.0f) << when;
        EXPECT_EQ(recorded.viewport().width, static_cast<float>(size.width)) << when;
        EXPECT_EQ(recorded.viewport().height, static_cast<float>(size.height)) << when;
        EXPECT_EQ(recorded.viewport().minDepth, 0.0f) << when;
        EXPECT_EQ(recorded.viewport().maxDepth, 1.0f) << when;
        EXPECT_EQ(recorded.scissor().offset.x, 0) << when;
        EXPECT_EQ(recorded.scissor().offset.y, 0) << when;
        EXPECT_EQ(recorded.scissor().extent.width, size.width) << when;
        EXPECT_EQ(recorded.scissor().extent.height, size.height) << when;
    };

    // Set before the first pass: allowed, and overridden when the pass begins.
    commands.setViewport(1, 2, 30, 40, 0.25f, 0.75f);
    commands.setScissor(3, 4, 50, 60);
    commands.beginRendering(ColorTarget{});
    expectFullImage("at the first beginRendering");

    // Set inside the first pass: it applies there...
    commands.setViewport(10, 10, 50, 50, 0.5f, 0.5f);
    commands.setScissor(5, 5, 20, 20);
    EXPECT_EQ(recorded.viewport().width, 50.0f);
    EXPECT_EQ(recorded.scissor().extent.width, 20u);
    commands.bindPipeline(pipeline_);
    commands.bindVertexBuffer(0, buffer_);
    commands.draw(3);
    commands.endRendering();

    // ...and not in the next pass.
    commands.beginRendering(ColorTarget{LoadOp::Load, StoreOp::Store});
    expectFullImage("at the second beginRendering");
    commands.bindPipeline(pipeline_);
    commands.bindVertexBuffer(0, buffer_);
    commands.draw(3);
    commands.endRendering();
    ASSERT_TRUE(device_->endFrame().has_value());

    device_.reset();
    EXPECT_EQ(log_.problems(), "");
}

namespace
{
    Barrier swapChainBarrier(const ResourceState before, const ResourceState after)
    {
        return Barrier{SwapChainImage{}, before, after};
    }
} // namespace

namespace
{
    // A triangle with every vertex at depth z, covering the middle of the image.
    std::vector<std::byte> triangleAtDepth(const float z)
    {
        const float positions[] = {0.0f, -0.5f, z, 0.5f, 0.5f, z, -0.5f, 0.5f, z};
        const auto *const bytes = reinterpret_cast<const std::byte *>(positions);
        return std::vector<std::byte>(bytes, bytes + sizeof(positions));
    }
} // namespace

// Acceptance (window test): two overlapping triangles drawn with depth test and write, the nearer one second and
// then first, render 3 frames each with no Warning or Error; a resize between frames recreates the depth image
// with no message either. Reversed-Z: the nearer triangle has the greater z.
TEST_F(VulkanDeviceWindowTest, OverlappingTrianglesWithDepthTestAndWriteRenderCleanlyAcrossAResize)
{
    EXPECT_TRUE(device_->depthFormat() == DepthFormat::D32Float || device_->depthFormat() == DepthFormat::X8D24Unorm ||
                device_->depthFormat() == DepthFormat::D16Unorm);

    const auto near = device_->createBuffer({1024, BufferUsage::Vertex});
    const auto far = device_->createBuffer({1024, BufferUsage::Vertex});
    ASSERT_TRUE(near.has_value() && far.has_value());
    ASSERT_TRUE(device_->writeBuffer(*near, 0, triangleAtDepth(0.8f)).has_value());
    ASSERT_TRUE(device_->writeBuffer(*far, 0, triangleAtDepth(0.2f)).has_value());

    const std::vector<std::byte> code = test_support::loadTestShader("test_triangle");
    const auto shader = device_->createShader({code});
    ASSERT_TRUE(shader.has_value()) << shader.error().message;
    GraphicsPipelineDescription description = test_support::testPipelineDescription(*shader);
    description.depth = DepthState{true, true};
    const auto depthPipeline = device_->createPipeline(description);
    ASSERT_TRUE(depthPipeline.has_value()) << depthPipeline.error().message;

    const auto drawFrame = [&](const BufferHandle first, const BufferHandle second) {
        const auto frame = device_->beginFrame();
        ASSERT_TRUE(frame.has_value() && *frame != nullptr);
        CommandList &commands = **frame;
        const DepthTarget depth;
        commands.beginRendering(ColorTarget{LoadOp::Clear, StoreOp::Store, {0.1f, 0.2f, 0.3f, 1.0f}}, &depth);
        commands.bindPipeline(*depthPipeline);
        commands.bindVertexBuffer(0, first);
        commands.draw(3);
        commands.bindVertexBuffer(0, second);
        commands.draw(3);
        commands.endRendering();
        ASSERT_TRUE(device_->endFrame().has_value());
    };
    for (int i = 0; i < 3; ++i)
    {
        drawFrame(*far, *near); // the nearer triangle second
    }
    for (int i = 0; i < 3; ++i)
    {
        drawFrame(*near, *far); // the nearer triangle first
    }
    EXPECT_TRUE(log_.messages().empty()) << log_.problems();

    ASSERT_NO_FATAL_FAILURE(resizeWindow(800, 600));
    drawFrame(*far, *near);
    EXPECT_EQ(device_->swapChainSize(), pixelsFor(800, 600));
    drawFrame(*near, *far);

    device_->destroy(*depthPipeline);
    device_->destroy(*shader);
    device_.reset();
    EXPECT_EQ(log_.problems(), "");
}

// A pass with depth that Loads its depth in a later frame, while the depth image is Undefined, and passes without
// depth in between, present with no Warning or Error.
TEST_F(VulkanDeviceWindowTest, DepthPassesThatLoadOrAreMixedWithColorOnlyPassesPresentCleanly)
{
    const std::vector<std::byte> code = test_support::loadTestShader("test_triangle");
    const auto shader = device_->createShader({code});
    ASSERT_TRUE(shader.has_value()) << shader.error().message;
    GraphicsPipelineDescription description = test_support::testPipelineDescription(*shader);
    description.depth = DepthState{true, false, CompareOp::GreaterOrEqual};
    const auto depthPipeline = device_->createPipeline(description);
    ASSERT_TRUE(depthPipeline.has_value()) << depthPipeline.error().message;

    for (int i = 0; i < 4; ++i)
    {
        const auto frame = device_->beginFrame();
        ASSERT_TRUE(frame.has_value() && *frame != nullptr);
        CommandList &commands = **frame;
        const DepthTarget load{LoadOp::Load, StoreOp::Store, 0.0f};
        commands.beginRendering(ColorTarget{LoadOp::Clear, StoreOp::Store, {0.1f, 0.2f, 0.3f, 1.0f}}, &load);
        commands.bindPipeline(*depthPipeline);
        commands.bindVertexBuffer(0, buffer_);
        commands.draw(3);
        commands.endRendering();
        commands.beginRendering(ColorTarget{LoadOp::Load, StoreOp::Store});
        commands.bindPipeline(pipeline_);
        commands.bindVertexBuffer(0, buffer_);
        commands.draw(3);
        commands.endRendering();
        const DepthTarget clear;
        commands.beginRendering(ColorTarget{LoadOp::Load, StoreOp::Store}, &clear);
        commands.bindPipeline(*depthPipeline);
        commands.bindVertexBuffer(0, buffer_);
        commands.draw(3);
        commands.endRendering();
        ASSERT_TRUE(device_->endFrame().has_value());
    }
    device_->destroy(*depthPipeline);
    device_->destroy(*shader);
    device_.reset();
    EXPECT_EQ(log_.problems(), "");
}

// A pipeline whose depth use differs from the pass's is skipped with one Error, and its draw is skipped too.
TEST_F(VulkanDeviceWindowTest, ADepthMismatchBetweenPipelineAndPassIsSkippedWithOneErrorMessageEach)
{
    const std::vector<std::byte> code = test_support::loadTestShader("test_triangle");
    const auto shader = device_->createShader({code});
    ASSERT_TRUE(shader.has_value()) << shader.error().message;
    GraphicsPipelineDescription description = test_support::testPipelineDescription(*shader);
    description.depth = DepthState{true, true};
    const auto depthPipeline = device_->createPipeline(description);
    ASSERT_TRUE(depthPipeline.has_value()) << depthPipeline.error().message;

    const auto frame = device_->beginFrame();
    ASSERT_TRUE(frame.has_value() && *frame != nullptr);
    CommandList &commands = **frame;
    commands.beginRendering(ColorTarget{});
    commands.bindVertexBuffer(0, buffer_);
    commands.bindPipeline(*depthPipeline);
    ASSERT_EQ(log_.messages().size(), 1u);
    EXPECT_EQ(log_.messages()[0].severity, Severity::Error);
    EXPECT_NE(log_.messages()[0].text.find("uses depth"), std::string::npos) << log_.messages()[0].text;
    commands.draw(3);
    EXPECT_EQ(log_.messages().size(), 2u);
    commands.endRendering();
    log_.clear();

    const DepthTarget depth;
    commands.beginRendering(ColorTarget{}, &depth);
    commands.bindVertexBuffer(0, buffer_);
    commands.bindPipeline(pipeline_);
    ASSERT_EQ(log_.messages().size(), 1u);
    EXPECT_EQ(log_.messages()[0].severity, Severity::Error);
    EXPECT_NE(log_.messages()[0].text.find("does not use depth"), std::string::npos) << log_.messages()[0].text;
    commands.endRendering();
    log_.clear();

    // The refused depth pipeline must not draw in a later pass that has depth.
    commands.beginRendering(ColorTarget{});
    commands.bindVertexBuffer(0, buffer_);
    commands.bindPipeline(*depthPipeline); // refused
    commands.endRendering();
    log_.clear();
    const DepthTarget later;
    commands.beginRendering(ColorTarget{}, &later);
    commands.bindVertexBuffer(0, buffer_);
    commands.draw(3);
    ASSERT_EQ(log_.messages().size(), 1u);
    EXPECT_EQ(log_.messages()[0].severity, Severity::Error);
    commands.endRendering();
    log_.clear();

    const DepthTarget bad{LoadOp::Clear, StoreOp::Store, std::nanf("")};
    commands.beginRendering(ColorTarget{}, &bad);
    EXPECT_EQ(log_.messages().size(), 1u);
    // No pass began, so a draw outside one is the next error, not a pass left open.
    commands.draw(3);
    EXPECT_EQ(log_.messages().size(), 2u);
    ASSERT_TRUE(device_->endFrame().has_value());
    // The colour image's move in the first pass, the depth image's in the second, and endFrame's to Present; the
    // failed beginRendering moved neither image.
    EXPECT_EQ(static_cast<const VulkanCommandList &>(commands).pipelineBarrierCount(), 3u);

    device_->destroy(*depthPipeline);
    device_->destroy(*shader);
}

// Acceptance (window test): explicit barriers around a Clear pass and a Load pass, a pass with no barrier first,
// and a frame with no pass each present with no Warning or Error. Each kind runs for more frames than the swap
// chain has images, so every image is used by it.
TEST_F(VulkanDeviceWindowTest, ExplicitBarriersImplicitTransitionsAndFramesWithNoPassPresentCleanly)
{
    constexpr int kFrames = 6;
    for (int i = 0; i < kFrames; ++i)
    {
        const auto frame = device_->beginFrame();
        ASSERT_TRUE(frame.has_value() && *frame != nullptr);
        CommandList &commands = **frame;
        commands.barrier(swapChainBarrier(ResourceState::Undefined, ResourceState::ColorAttachment));
        commands.beginRendering(ColorTarget{LoadOp::Clear, StoreOp::Store, {0.1f, 0.2f, 0.3f, 1.0f}});
        commands.endRendering();
        commands.barrier(swapChainBarrier(ResourceState::ColorAttachment, ResourceState::ColorAttachment));
        commands.beginRendering(ColorTarget{LoadOp::Load, StoreOp::Store});
        commands.bindPipeline(pipeline_);
        commands.bindVertexBuffer(0, buffer_);
        commands.draw(3);
        commands.endRendering();
        ASSERT_TRUE(device_->endFrame().has_value());
        // The two barriers, and endFrame's move to Present; beginRendering found the image a colour attachment.
        EXPECT_EQ(static_cast<const VulkanCommandList &>(commands).pipelineBarrierCount(), 3u);
    }
    for (int i = 0; i < kFrames; ++i)
    {
        const auto frame = device_->beginFrame();
        ASSERT_TRUE(frame.has_value() && *frame != nullptr);
        CommandList &commands = **frame;
        commands.beginRendering(ColorTarget{});
        commands.bindPipeline(pipeline_);
        commands.bindVertexBuffer(0, buffer_);
        commands.draw(3);
        commands.endRendering();
        ASSERT_TRUE(device_->endFrame().has_value());
        // beginRendering's own move to ColorAttachment, and endFrame's move to Present.
        EXPECT_EQ(static_cast<const VulkanCommandList &>(commands).pipelineBarrierCount(), 2u);
    }
    for (int i = 0; i < kFrames; ++i)
    {
        const auto frame = device_->beginFrame();
        ASSERT_TRUE(frame.has_value() && *frame != nullptr);
        ASSERT_TRUE(device_->endFrame().has_value());
        // Only endFrame's move to Present, from Undefined.
        EXPECT_EQ(static_cast<const VulkanCommandList &>(**frame).pipelineBarrierCount(), 1u);
    }
    device_.reset();
    EXPECT_EQ(log_.problems(), "");
}

// Acceptance (window test): in a later frame than the first, a Load pass recorded while the image is Undefined
// (with no barrier first, as the frame's first pass) presents with no Warning or Error.
TEST_F(VulkanDeviceWindowTest, ALoadPassWhileTheImageIsUndefinedInALaterFramePresentsCleanly)
{
    ASSERT_TRUE(presentFrames(3));
    for (int i = 0; i < 6; ++i)
    {
        const auto frame = device_->beginFrame();
        ASSERT_TRUE(frame.has_value() && *frame != nullptr);
        CommandList &commands = **frame;
        commands.beginRendering(ColorTarget{LoadOp::Load, StoreOp::Store});
        commands.bindPipeline(pipeline_);
        commands.bindVertexBuffer(0, buffer_);
        commands.draw(3);
        commands.endRendering();
        ASSERT_TRUE(device_->endFrame().has_value());
    }
    device_.reset();
    EXPECT_EQ(log_.problems(), "");
}

// endFrame moves the image to Present only when it is not already there.
TEST_F(VulkanDeviceWindowTest, AnImageAlreadyPresentIsNotMovedAgainByEndFrame)
{
    for (int i = 0; i < 6; ++i)
    {
        const auto frame = device_->beginFrame();
        ASSERT_TRUE(frame.has_value() && *frame != nullptr);
        CommandList &commands = **frame;
        if (i % 2 == 0)
        {
            commands.barrier(swapChainBarrier(ResourceState::Undefined, ResourceState::Present));
            ASSERT_TRUE(device_->endFrame().has_value());
            EXPECT_EQ(static_cast<const VulkanCommandList &>(commands).pipelineBarrierCount(), 1u);
        }
        else
        {
            commands.beginRendering(ColorTarget{});
            commands.bindPipeline(pipeline_);
            commands.bindVertexBuffer(0, buffer_);
            commands.draw(3);
            commands.endRendering();
            commands.barrier(swapChainBarrier(ResourceState::ColorAttachment, ResourceState::Present));
            ASSERT_TRUE(device_->endFrame().has_value());
            EXPECT_EQ(static_cast<const VulkanCommandList &>(commands).pipelineBarrierCount(), 2u);
        }
    }
    device_.reset();
    EXPECT_EQ(log_.problems(), "");
}

TEST_F(VulkanDeviceWindowTest, BarrierOnATestImageIsSkippedWithOneErrorAndLeavesTheSwapChainImageUntracked)
{
    const auto frame = device_->beginFrame();
    ASSERT_TRUE(frame.has_value() && *frame != nullptr);
    CommandList &commands = **frame;
    const auto &recorded = static_cast<const VulkanCommandList &>(commands);

    commands.barrier(Barrier{TestImage{1}, ResourceState::Undefined, ResourceState::ShaderRead});
    ASSERT_EQ(log_.messages().size(), 1u) << log_.problems();
    EXPECT_EQ(log_.messages()[0].severity, Severity::Error);
    EXPECT_NE(log_.messages()[0].text.find("TestImage"), std::string::npos) << log_.messages()[0].text;
    EXPECT_EQ(recorded.pipelineBarrierCount(), 0u);
    log_.clear();

    // The rejected barrier left the swap chain image Undefined, so this one is accepted and recorded.
    commands.barrier(swapChainBarrier(ResourceState::Undefined, ResourceState::ColorAttachment));
    EXPECT_TRUE(log_.messages().empty()) << log_.problems();
    EXPECT_EQ(recorded.pipelineBarrierCount(), 1u);

    ASSERT_TRUE(device_->endFrame().has_value());
    ASSERT_TRUE(presentFrames(3));
    device_.reset();
    EXPECT_EQ(log_.problems(), "");
}

TEST_F(VulkanDeviceWindowTest, BarrierMisuseIsSkippedWithOneErrorMessageEach)
{
    const auto frame = device_->beginFrame();
    ASSERT_TRUE(frame.has_value() && *frame != nullptr);
    CommandList &commands = **frame;
    const auto &recorded = static_cast<const VulkanCommandList &>(commands);

    const auto expectOneError = [this](const char *const what) {
        ASSERT_EQ(log_.messages().size(), 1u) << what << ":\n" << log_.problems();
        EXPECT_EQ(log_.messages()[0].severity, Severity::Error) << what;
        log_.clear();
    };

    commands.barrier(swapChainBarrier(ResourceState::ColorAttachment, ResourceState::Present));
    ASSERT_EQ(log_.messages().size(), 1u) << log_.problems();
    EXPECT_NE(log_.messages()[0].text.find("Undefined"), std::string::npos) << log_.messages()[0].text;
    EXPECT_NE(log_.messages()[0].text.find("ColorAttachment"), std::string::npos) << log_.messages()[0].text;
    expectOneError("barrier from a state the image is not in");
    commands.barrier(swapChainBarrier(ResourceState::Undefined, ResourceState::Undefined));
    expectOneError("barrier to Undefined");
    commands.barrier(swapChainBarrier(ResourceState::Undefined, ResourceState::ShaderRead));
    expectOneError("barrier moving the swap chain image to ShaderRead");
    EXPECT_EQ(recorded.pipelineBarrierCount(), 0u);

    commands.beginRendering(ColorTarget{});
    commands.barrier(swapChainBarrier(ResourceState::ColorAttachment, ResourceState::ColorAttachment));
    expectOneError("barrier inside a pass");
    EXPECT_EQ(recorded.pipelineBarrierCount(), 1u); // beginRendering's own
    commands.endRendering();
    ASSERT_TRUE(device_->endFrame().has_value());

    commands.barrier(swapChainBarrier(ResourceState::Undefined, ResourceState::ColorAttachment));
    expectOneError("barrier after endFrame");

    ASSERT_TRUE(presentFrames(3));
    device_.reset();
    EXPECT_EQ(log_.problems(), "");
}

// Acceptance (window test): writeTexture between beginFrame and endFrame succeeds, and the frame presents with no
// Warning or Error.
TEST_F(VulkanDeviceWindowTest, WriteTextureWhileRecordingSucceedsAndTheFramePresentsCleanly)
{
    const auto texture = device_->createTexture({4, 4});
    ASSERT_TRUE(texture.has_value()) << texture.error().message;
    const std::vector<std::byte> pixels(64, std::byte{0x40});

    // A frame already submitted and still executing when the upload waits for it.
    ASSERT_TRUE(presentFrames(1));

    const auto frame = device_->beginFrame();
    ASSERT_TRUE(frame.has_value() && *frame != nullptr);
    CommandList &commands = **frame;
    commands.beginRendering(ColorTarget{});
    commands.bindPipeline(pipeline_);
    commands.bindVertexBuffer(0, buffer_);
    commands.draw(3);
    commands.endRendering();
    const auto written = device_->writeTexture(*texture, pixels);
    ASSERT_TRUE(written.has_value()) << written.error().message;
    ASSERT_TRUE(device_->endFrame().has_value());

    device_->destroy(*texture);
    ASSERT_TRUE(presentFrames(3));
    device_.reset();
    EXPECT_EQ(log_.problems(), "");
}

// Acceptance (window test): while frame n is recorded framesBegun() is n and framesFinished() n - 1 or n - 2; after a
// waitIdle() or a writeTexture in the frame it is n - 1; after endFrame and a waitIdle() both are n.
TEST_F(VulkanDeviceWindowTest, FramesBegunAndFinishedCountTheFramesTheGpuIsDoneWith)
{
    const auto texture = device_->createTexture({4, 4});
    ASSERT_TRUE(texture.has_value()) << texture.error().message;
    const std::vector<std::byte> pixels(64, std::byte{0x40});

    const auto record = [this] {
        (void)pumpEvents();
        const auto frame = device_->beginFrame();
        ASSERT_TRUE(frame.has_value() && *frame != nullptr);
        CommandList &commands = **frame;
        commands.beginRendering(ColorTarget{});
        commands.bindPipeline(pipeline_);
        commands.bindVertexBuffer(0, buffer_);
        commands.draw(3);
        commands.endRendering();
    };
    const auto expectCountsWhileRecording = [this](const uint64_t n) {
        EXPECT_EQ(device_->framesBegun(), n);
        const uint64_t finished = device_->framesFinished();
        EXPECT_TRUE(finished + 1 == n || finished + 2 == n)
            << "frame " << n << ", finished " << finished;
    };

    uint64_t n = 0;
    for (int i = 0; i < 4; ++i)
    {
        ASSERT_NO_FATAL_FAILURE(record());
        expectCountsWhileRecording(++n);
        ASSERT_TRUE(device_->endFrame().has_value());
    }

    // A refused write waits for nothing. Only beginFrame and a wait move framesFinished(), so just after endFrame it
    // is below n however fast the GPU is, and a wait would make it n.
    const uint64_t finishedAfterEndFrame = device_->framesFinished();
    EXPECT_LT(finishedAfterEndFrame, device_->framesBegun());
    const auto shortWrite = device_->writeTexture(*texture, std::span(pixels).first(63));
    ASSERT_FALSE(shortWrite.has_value());
    EXPECT_EQ(shortWrite.error().code, ngen::ErrorCode::InvalidArgument);
    const auto stale = device_->createTexture({4, 4});
    ASSERT_TRUE(stale.has_value()) << stale.error().message;
    device_->destroy(*stale);
    const auto staleWrite = device_->writeTexture(*stale, pixels);
    ASSERT_FALSE(staleWrite.has_value());
    EXPECT_EQ(staleWrite.error().code, ngen::ErrorCode::InvalidArgument);
    EXPECT_EQ(device_->framesFinished(), finishedAfterEndFrame);

    ASSERT_NO_FATAL_FAILURE(record());
    expectCountsWhileRecording(++n);
    device_->waitIdle();
    EXPECT_EQ(device_->framesBegun(), n);
    EXPECT_EQ(device_->framesFinished(), n - 1);
    ASSERT_TRUE(device_->endFrame().has_value());

    ASSERT_NO_FATAL_FAILURE(record());
    expectCountsWhileRecording(++n);
    const auto written = device_->writeTexture(*texture, pixels);
    ASSERT_TRUE(written.has_value()) << written.error().message;
    EXPECT_EQ(device_->framesBegun(), n);
    EXPECT_EQ(device_->framesFinished(), n - 1);
    ASSERT_TRUE(device_->endFrame().has_value());

    device_->waitIdle();
    EXPECT_EQ(device_->framesBegun(), n);
    EXPECT_EQ(device_->framesFinished(), n);
    device_.reset();
    EXPECT_EQ(log_.problems(), "");
}

namespace
{
    // The window test's device with the textured shader's pipeline, a quad's vertex buffer, and the Frame group (a
    // uniform buffer of the quad's scale) and Material group (a 4 x 4 texture and a sampler) it reads.
    class VulkanDeviceTexturedTest : public VulkanDeviceWindowTest
    {
    protected:
        void SetUp() override
        {
            VulkanDeviceWindowTest::SetUp();
            if (HasFatalFailure())
            {
                return;
            }

            const std::vector<std::byte> code = test_support::loadTestShader("test_textured");
            const auto shader = device_->createShader({code});
            ASSERT_TRUE(shader.has_value()) << shader.error().message;
            const auto pipeline = device_->createPipeline(test_support::texturedPipelineDescription(*shader));
            ASSERT_TRUE(pipeline.has_value()) << pipeline.error().message;
            texturedPipeline_ = *pipeline;
            device_->destroy(*shader);

            const auto quad = device_->createBuffer({64, BufferUsage::Vertex});
            ASSERT_TRUE(quad.has_value()) << quad.error().message;
            quad_ = *quad;
            ASSERT_TRUE(device_->writeBuffer(quad_, 0, test_support::quadVertices()).has_value());

            const auto uniform = device_->createBuffer({256, BufferUsage::Uniform});
            ASSERT_TRUE(uniform.has_value()) << uniform.error().message;
            uniform_ = *uniform;
            const float scale[] = {1.5f, 1.5f};
            ASSERT_TRUE(device_->writeBuffer(uniform_, 0, std::as_bytes(std::span(scale))).has_value());

            const auto texture = device_->createTexture({4, 4});
            ASSERT_TRUE(texture.has_value()) << texture.error().message;
            texture_ = *texture;
            std::vector<std::byte> pixels(64);
            for (size_t i = 0; i < pixels.size(); ++i)
            {
                pixels[i] = static_cast<std::byte>(i * 4);
            }
            ASSERT_TRUE(device_->writeTexture(texture_, pixels).has_value());

            const auto sampler = device_->createSampler({Filter::Nearest, Filter::Nearest});
            ASSERT_TRUE(sampler.has_value()) << sampler.error().message;
            sampler_ = *sampler;

            const auto frameGroup = device_->createBindGroup(
                BindGroupDescription{test_support::texturedFrameLayout(), {{0, uniform_}}});
            ASSERT_TRUE(frameGroup.has_value()) << frameGroup.error().message;
            frameGroup_ = *frameGroup;
            const auto materialGroup = makeMaterialGroup();
            ASSERT_TRUE(materialGroup.has_value()) << materialGroup.error().message;
            materialGroup_ = *materialGroup;
        }

        [[nodiscard]] std::expected<BindGroupHandle, ngen::Error> makeMaterialGroup() const
        {
            return device_->createBindGroup(
                BindGroupDescription{test_support::texturedMaterialLayout(), {{0, texture_}, {1, sampler_}}});
        }

        // Binds the textured pipeline and the quad, both groups and the push constants (inside a pass).
        void bindEverything(CommandList &commands, const BindGroupHandle materialGroup) const
        {
            commands.bindPipeline(texturedPipeline_);
            commands.bindVertexBuffer(0, quad_);
            commands.bindGroup(BindingSlot::Frame, frameGroup_);
            commands.bindGroup(BindingSlot::Material, materialGroup);
            commands.pushConstants(std::as_bytes(std::span(offset_)));
        }

        const float offset_[2] = {0.1f, -0.1f};
        PipelineHandle texturedPipeline_;
        BufferHandle quad_;
        BufferHandle uniform_;
        TextureHandle texture_;
        SamplerHandle sampler_;
        BindGroupHandle frameGroup_;
        BindGroupHandle materialGroup_;
    };
} // namespace

// Acceptance (window test): the textured shader, with a Frame group holding a uniform buffer, a Material group of a
// texture and a sampler, and an 8-byte push constant, draws a textured quad (a TriangleStrip of 4 vertices) in 3
// presented frames with no Warning or Error. Validation checks each draw has every set and push constant the
// shader reads.
TEST_F(VulkanDeviceTexturedTest, ATexturedQuadDrawsInThreePresentedFramesWithNoValidationMessages)
{
    for (int i = 0; i < 3; ++i)
    {
        (void)pumpEvents();
        const auto frame = device_->beginFrame();
        ASSERT_TRUE(frame.has_value()) << frame.error().message;
        ASSERT_NE(*frame, nullptr);
        CommandList &commands = **frame;
        commands.beginRendering(ColorTarget{LoadOp::Clear, StoreOp::Store, {0.1f, 0.2f, 0.3f, 1.0f}});
        bindEverything(commands, materialGroup_);
        commands.draw(4);
        commands.endRendering();
        const auto ended = device_->endFrame();
        ASSERT_TRUE(ended.has_value()) << ended.error().message;
    }
    EXPECT_TRUE(log_.messages().empty()) << log_.problems();

    device_.reset();
    EXPECT_EQ(log_.problems(), "");
}

TEST_F(VulkanDeviceTexturedTest, BindGroupAndPushConstantsMisuseIsSkippedWithOneErrorMessageEach)
{
    const auto otherTexture = device_->createTexture({2, 2});
    ASSERT_TRUE(otherTexture.has_value());
    const auto orphaned = device_->createBindGroup(
        BindGroupDescription{test_support::texturedMaterialLayout(), {{0, *otherTexture}, {1, sampler_}}});
    ASSERT_TRUE(orphaned.has_value());
    device_->destroy(*otherTexture);
    const auto stale = makeMaterialGroup();
    ASSERT_TRUE(stale.has_value());
    device_->destroy(*stale);

    const auto frame = device_->beginFrame();
    ASSERT_TRUE(frame.has_value() && *frame != nullptr);
    CommandList &commands = **frame;
    const auto expectOneError = [this](const char *const what) {
        ASSERT_EQ(log_.messages().size(), 1u) << what << ":\n" << log_.problems();
        EXPECT_EQ(log_.messages()[0].severity, Severity::Error) << what;
        log_.clear();
    };
    const auto offset = std::as_bytes(std::span(offset_));

    commands.bindGroup(BindingSlot::Material, materialGroup_);
    expectOneError("bindGroup outside a pass");
    commands.pushConstants(offset);
    expectOneError("pushConstants outside a pass");

    commands.beginRendering(ColorTarget{});
    commands.bindGroup(BindingSlot::Material, materialGroup_);
    expectOneError("bindGroup with no pipeline bound");
    commands.pushConstants(offset);
    expectOneError("pushConstants with no pipeline bound");

    commands.bindPipeline(texturedPipeline_);
    commands.bindVertexBuffer(0, quad_);
    commands.bindGroup(BindingSlot::Material, BindGroupHandle{});
    expectOneError("bindGroup with a null group");
    commands.bindGroup(BindingSlot::Material, *stale);
    expectOneError("bindGroup with a stale group");
    commands.bindGroup(BindingSlot::Material, *orphaned);
    ASSERT_EQ(log_.messages().size(), 1u) << log_.problems();
    EXPECT_NE(log_.messages()[0].text.find("binding 0"), std::string::npos) << log_.messages()[0].text;
    expectOneError("bindGroup with a destroyed texture");
    commands.bindGroup(BindingSlot::Pass, materialGroup_);
    expectOneError("bindGroup whose layout differs from the pipeline's at the slot");
    commands.pushConstants(offset.first(4));
    expectOneError("pushConstants of the wrong size");

    commands.bindGroup(BindingSlot::Frame, frameGroup_);
    commands.pushConstants(offset);
    commands.draw(4);
    expectOneError("draw with no Material group bound");
    const auto expectOneErrorNaming = [this, &expectOneError](const std::string &text, const char *const what) {
        ASSERT_EQ(log_.messages().size(), 1u) << what << ":\n" << log_.problems();
        EXPECT_NE(log_.messages()[0].text.find(text), std::string::npos) << what << ": " << log_.messages()[0].text;
        expectOneError(what);
    };

    // bindPipeline clears the groups: with the Frame group and push constants set again, the draw lacks only the
    // Material group.
    commands.bindGroup(BindingSlot::Material, materialGroup_);
    commands.bindPipeline(texturedPipeline_);
    commands.bindGroup(BindingSlot::Frame, frameGroup_);
    commands.pushConstants(offset);
    commands.draw(4);
    expectOneErrorNaming("slot 2", "draw with the Material group cleared by bindPipeline");

    // bindPipeline clears the push constants: with both groups bound again, the draw lacks only them.
    commands.bindPipeline(texturedPipeline_);
    commands.bindGroup(BindingSlot::Frame, frameGroup_);
    commands.bindGroup(BindingSlot::Material, materialGroup_);
    commands.draw(4);
    expectOneErrorNaming("push constants", "draw with the push constants cleared by bindPipeline");
    commands.pushConstants(offset);
    commands.draw(4);
    EXPECT_TRUE(log_.messages().empty()) << log_.problems();
    commands.endRendering();

    // The groups ended with the pass; the pipeline is still bound. A group is checked before the push constants.
    commands.beginRendering(ColorTarget{LoadOp::Load, StoreOp::Store});
    commands.draw(4);
    expectOneErrorNaming("slot 0", "draw in a later pass with no group bound in it");
    commands.endRendering();

    // The push constants end with the pass too: a pipeline with push constants and no groups shows it.
    const std::vector<std::byte> code = test_support::loadTestShader("test_triangle");
    const auto shader = device_->createShader({code});
    ASSERT_TRUE(shader.has_value());
    GraphicsPipelineDescription pushOnlyDescription = test_support::testPipelineDescription(*shader);
    pushOnlyDescription.pushConstantSize = 8;
    const auto pushOnly = device_->createPipeline(pushOnlyDescription);
    ASSERT_TRUE(pushOnly.has_value()) << pushOnly.error().message;
    device_->destroy(*shader);
    commands.beginRendering(ColorTarget{LoadOp::Load, StoreOp::Store});
    commands.bindPipeline(*pushOnly);
    commands.bindVertexBuffer(0, buffer_);
    commands.pushConstants(offset);
    commands.draw(3);
    EXPECT_TRUE(log_.messages().empty()) << log_.problems();
    commands.endRendering();
    commands.beginRendering(ColorTarget{LoadOp::Load, StoreOp::Store});
    commands.draw(3);
    expectOneErrorNaming("push constants", "draw in a later pass with no push constants set in it");
    commands.endRendering();
    ASSERT_TRUE(device_->endFrame().has_value());
    device_->destroy(*pushOnly);

    ASSERT_TRUE(presentFrames(3));
    device_.reset();
    EXPECT_EQ(log_.problems(), "");
}

// A group created while recording is bound in that frame; a group destroyed while a frame uses it, with the
// texture it holds, lives until that frame finishes (validation reports a set freed while in use).
TEST_F(VulkanDeviceTexturedTest, GroupsCreatedAndDestroyedWhileRecordingAreUsedSafely)
{
    for (int i = 0; i < 4; ++i)
    {
        const auto frame = device_->beginFrame();
        ASSERT_TRUE(frame.has_value() && *frame != nullptr);
        CommandList &commands = **frame;

        const auto texture = device_->createTexture({4, 4});
        ASSERT_TRUE(texture.has_value());
        const auto group = device_->createBindGroup(
            BindGroupDescription{test_support::texturedMaterialLayout(), {{0, *texture}, {1, sampler_}}});
        ASSERT_TRUE(group.has_value()) << group.error().message;

        commands.beginRendering(ColorTarget{});
        bindEverything(commands, *group);
        device_->destroy(*group);
        device_->destroy(*texture);
        commands.draw(4);
        commands.endRendering();
        ASSERT_TRUE(device_->endFrame().has_value());
        EXPECT_TRUE(log_.messages().empty()) << log_.problems();
    }

    ASSERT_TRUE(presentFrames(3));
    device_.reset();
    EXPECT_EQ(log_.problems(), "");
}

namespace
{
    // The window test's device with four samples per pixel.
    class VulkanDeviceMultisampleWindowTest : public VulkanDeviceWindowTest
    {
    protected:
        VulkanDeviceMultisampleWindowTest() : VulkanDeviceWindowTest(4)
        {
        }

        // The test pipeline's description with the coverage shader, which gives alpha 0.5.
        [[nodiscard]] PipelineHandle makePipeline(const bool alphaToCoverage, const DepthState &depth) const
        {
            const auto shader = device_->createShader({test_support::loadTestShader("test_coverage")});
            EXPECT_TRUE(shader.has_value()) << (shader.has_value() ? "" : shader.error().message);
            GraphicsPipelineDescription description =
                test_support::testPipelineDescription(shader.value_or(ShaderHandle{}));
            description.alphaToCoverage = alphaToCoverage;
            description.depth = depth;
            const auto pipeline = device_->createPipeline(description);
            EXPECT_TRUE(pipeline.has_value()) << (pipeline.has_value() ? "" : pipeline.error().message);
            return pipeline.value_or(PipelineHandle{});
        }

        // Presents 3 frames recorded by record, resizes the window, and presents 3 more. Each frame records `barriers`
        // pipeline barriers, as it does with one sample.
        template <typename Record>
        void presentAcrossAResize(const uint32_t barriers, const Record &record)
        {
            const auto presentThree = [&](const PixelSize size) {
                for (int i = 0; i < 3; ++i)
                {
                    (void)pumpEvents();
                    const auto frame = device_->beginFrame();
                    ASSERT_TRUE(frame.has_value()) << frame.error().message;
                    ASSERT_NE(*frame, nullptr);
                    EXPECT_EQ(device_->swapChainSize(), size);
                    record(**frame);
                    const auto ended = device_->endFrame();
                    ASSERT_TRUE(ended.has_value()) << ended.error().message;
                    EXPECT_EQ(static_cast<const VulkanCommandList &>(**frame).pipelineBarrierCount(), barriers);
                }
            };
            ASSERT_NO_FATAL_FAILURE(presentThree(pixelsFor(640, 480)));
            ASSERT_NO_FATAL_FAILURE(resizeWindow(800, 600));
            ASSERT_NO_FATAL_FAILURE(presentThree(pixelsFor(800, 600)));

            device_.reset();
            EXPECT_EQ(log_.problems(), "");
        }
    };
} // namespace

// Acceptance (window test): on a device created with sampleCount 4, a Clear pass presents 3 frames with no Warning or
// Error, before and after a resize.
TEST_F(VulkanDeviceMultisampleWindowTest, AClearPassPresentsCleanlyAcrossAResize)
{
    EXPECT_EQ(device_->sampleCount(), 4u);
    presentAcrossAResize(2, [this](CommandList &commands) {
        commands.beginRendering(ColorTarget{LoadOp::Clear, StoreOp::Store, {0.1f, 0.2f, 0.3f, 1.0f}});
        commands.bindPipeline(pipeline_);
        commands.bindVertexBuffer(0, buffer_);
        commands.draw(3);
        commands.endRendering();
    });
}

// Acceptance (window test): so does a Clear pass with depth followed by a Load pass with depth. Validation checks the
// framebuffers, clear values and depth image match the multisampled passes.
TEST_F(VulkanDeviceMultisampleWindowTest, AClearPassThenALoadPassWithDepthPresentCleanlyAcrossAResize)
{
    const PipelineHandle depthPipeline = makePipeline(false, DepthState{true, true, CompareOp::GreaterOrEqual});
    // The colour image's move, the depth image's, and endFrame's.
    presentAcrossAResize(3, [this, depthPipeline](CommandList &commands) {
        for (const LoadOp load : {LoadOp::Clear, LoadOp::Load})
        {
            const DepthTarget depth{load, StoreOp::Store, 0.0f};
            commands.beginRendering(ColorTarget{load, StoreOp::Store, {0.1f, 0.2f, 0.3f, 1.0f}}, &depth);
            commands.bindPipeline(depthPipeline);
            commands.bindVertexBuffer(0, buffer_);
            commands.draw(3);
            commands.endRendering();
        }
    });
}

// Acceptance (window test): so does a pass drawing a pipeline with alphaToCoverage.
TEST_F(VulkanDeviceMultisampleWindowTest, AnAlphaToCoveragePipelinePresentsCleanlyAcrossAResize)
{
    const PipelineHandle coverage = makePipeline(true, DepthState{});
    presentAcrossAResize(2, [this, coverage](CommandList &commands) {
        commands.beginRendering(ColorTarget{LoadOp::Clear, StoreOp::Store, {0.1f, 0.2f, 0.3f, 1.0f}});
        commands.bindPipeline(coverage);
        commands.bindVertexBuffer(0, buffer_);
        commands.draw(3);
        commands.endRendering();
    });
}

// The barrier target SwapChainImage names both images: explicit barriers, including one to Present and back, and
// frames with no pass move both, and are accepted and counted as with one sample.
TEST_F(VulkanDeviceMultisampleWindowTest, ExplicitBarriersAndFramesWithNoPassMoveBothImagesCleanly)
{
    constexpr int kFrames = 6;
    for (int i = 0; i < kFrames; ++i)
    {
        const auto frame = device_->beginFrame();
        ASSERT_TRUE(frame.has_value() && *frame != nullptr);
        CommandList &commands = **frame;
        const auto &recorded = static_cast<const VulkanCommandList &>(commands);
        if (i % 2 == 0)
        {
            commands.barrier(swapChainBarrier(ResourceState::Undefined, ResourceState::ColorAttachment));
            commands.beginRendering(ColorTarget{});
            commands.endRendering();
            commands.barrier(swapChainBarrier(ResourceState::ColorAttachment, ResourceState::Present));
            commands.barrier(swapChainBarrier(ResourceState::Present, ResourceState::ColorAttachment));
            commands.beginRendering(ColorTarget{LoadOp::Load, StoreOp::Store});
            commands.bindPipeline(pipeline_);
            commands.bindVertexBuffer(0, buffer_);
            commands.draw(3);
            commands.endRendering();
        }
        ASSERT_TRUE(device_->endFrame().has_value());
        EXPECT_EQ(recorded.pipelineBarrierCount(), i % 2 == 0 ? 4u : 1u);
    }
    device_.reset();
    EXPECT_EQ(log_.problems(), "");
}

// The swap chain's multisampled image exists only with a context sample count above 1, and like the depth image is in
// device-local memory from the context's allocator.
TEST_F(VulkanDeviceWindowTest, ASwapChainHasAMultisampledImageOnlyWithMoreThanOneSample)
{
    // The window is given to one swap chain at a time.
    device_.reset();
    const auto handles = window_->nativeWindow();
    ASSERT_TRUE(handles.has_value()) << handles.error().message;
    for (const uint32_t sampleCount : {1u, 4u})
    {
        const auto context = VulkanContext::create("ngen_rhi_vulkan_tests", true, true, log_.sink(), sampleCount);
        ASSERT_TRUE(context.has_value()) << context.error().message;
        ASSERT_EQ((*context)->sampleCount(), sampleCount);
        RenderPassCache passes((*context)->device(), toVulkan((*context)->depthFormat()));
        const auto surface = createSurface((*context)->instance(), *handles);
        ASSERT_TRUE(surface.has_value()) << surface.error().message;
        {
            const auto swapChain = SwapChain::create(**context, passes, *surface, window_->pixelSize(), nullptr);
            EXPECT_TRUE(swapChain.has_value() && *swapChain != nullptr);
            if (swapChain.has_value() && *swapChain != nullptr)
            {
                EXPECT_EQ((*swapChain)->multisampledImage() != VK_NULL_HANDLE, sampleCount > 1);
                EXPECT_NE((*swapChain)->depthImage(), VkImage{VK_NULL_HANDLE});

                // Nothing else has allocated from this context: the depth image, and the multisampled one.
                const VmaAllocator allocator = (*context)->allocator();
                VmaTotalStatistics stats{};
                vmaCalculateStatistics(allocator, &stats);
                EXPECT_EQ(stats.total.statistics.allocationCount, sampleCount > 1 ? 2u : 1u);
                for (uint32_t type = 0; type < VK_MAX_MEMORY_TYPES; ++type)
                {
                    if (stats.memoryType[type].statistics.allocationCount > 0)
                    {
                        VkMemoryPropertyFlags properties = 0;
                        vmaGetMemoryTypeProperties(allocator, type, &properties);
                        EXPECT_NE(properties & VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, 0u) << "memory type " << type;
                    }
                }
            }
        }
        vkDestroySurfaceKHR((*context)->instance(), *surface, nullptr);
    }
    EXPECT_EQ(log_.problems(), "");
}

namespace
{
    // The resources the parity cases use, made the same way on each device.
    struct ParityResources
    {
        PipelineHandle pipeline;         // the test pipeline: vertex binding 0, no depth
        PipelineHandle depthPipeline;    // the test pipeline with depth test and write
        PipelineHandle texturePipeline;  // the test pipeline, drawing only to a texture
        PipelineHandle texturedPipeline; // Frame and Material layouts, 8 bytes of push constants
        PipelineHandle instancePipeline; // the test pipeline with its vertex binding per-instance
        PipelineHandle stalePipeline;
        BufferHandle vertices; // 1024 bytes, Vertex
        BufferHandle indices;  // 64 bytes, Index
        BufferHandle uniform;  // 256 bytes, Uniform
        BufferHandle staleBuffer;
        BindGroupHandle frameGroup;
        BindGroupHandle materialGroup;
        BindGroupHandle staleGroup;
        BindGroupHandle orphanedGroup; // a Material group whose texture has been destroyed

        TextureHandle ordinaryTexture; // no render target
        TextureHandle staleTexture;
        TextureHandle renderTarget;      // 16 x 16, 4 samples, as texturePipeline draws to
        TextureHandle depthTexture;      // a Depth one of its size and sample count
        TextureHandle widerDepth;        // 32 x 16
        TextureHandle tallerDepth;       // 16 x 32
        TextureHandle singleSampleDepth; // 16 x 16 with one sample
        BindGroupHandle renderTargetGroup; // a Material group sampling renderTarget
    };

    TextureDescription renderTargetDescription(const TextureFormat format, const uint32_t width, const uint32_t height,
                                               const uint32_t sampleCount)
    {
        TextureDescription description{width, height, format};
        description.renderTarget = true;
        description.sampleCount = sampleCount;
        return description;
    }

    ColorTarget colorTo(const TextureHandle texture)
    {
        ColorTarget target;
        target.texture = texture;
        return target;
    }

    DepthTarget depthTo(const TextureHandle texture)
    {
        DepthTarget target;
        target.texture = texture;
        return target;
    }

    template <typename T>
    T made(std::expected<T, ngen::Error> result, const char *const what)
    {
        EXPECT_TRUE(result.has_value()) << what << ": " << (result.has_value() ? "" : result.error().message);
        return result.value_or(T{});
    }

    ParityResources makeParityResources(Device &device, const std::vector<std::byte> &triangleCode,
                                        const std::vector<std::byte> &texturedCode)
    {
        ParityResources resources;
        const ShaderHandle triangle = made(device.createShader({triangleCode}), "triangle shader");
        const ShaderHandle textured = made(device.createShader({texturedCode}), "textured shader");
        const GraphicsPipelineDescription description = test_support::testPipelineDescription(triangle);
        resources.pipeline = made(device.createPipeline(description), "pipeline");
        GraphicsPipelineDescription depthDescription = description;
        depthDescription.depth = DepthState{true, true};
        resources.depthPipeline = made(device.createPipeline(depthDescription), "depth pipeline");
        GraphicsPipelineDescription textureDescription = description;
        textureDescription.targets = {TextureTarget{TextureFormat::R16G16B16A16Float, 4}};
        resources.texturePipeline = made(device.createPipeline(textureDescription), "texture pipeline");
        resources.texturedPipeline =
            made(device.createPipeline(test_support::texturedPipelineDescription(textured)), "textured pipeline");
        GraphicsPipelineDescription instanceDescription = description;
        instanceDescription.bindings = {VertexBinding{0, 3 * sizeof(float), true}};
        resources.instancePipeline = made(device.createPipeline(instanceDescription), "instance pipeline");
        resources.stalePipeline = made(device.createPipeline(description), "stale pipeline");
        device.destroy(resources.stalePipeline);
        device.destroy(triangle);
        device.destroy(textured);

        resources.vertices = made(device.createBuffer({1024, BufferUsage::Vertex}), "vertices");
        resources.indices = made(device.createBuffer({64, BufferUsage::Index}), "indices");
        resources.uniform = made(device.createBuffer({256, BufferUsage::Uniform}), "uniform");
        resources.staleBuffer = made(device.createBuffer({256, BufferUsage::Vertex}), "stale buffer");
        device.destroy(resources.staleBuffer);

        const TextureHandle texture = made(device.createTexture({4, 4}), "texture");
        const TextureHandle doomed = made(device.createTexture({4, 4}), "doomed texture");
        const SamplerHandle sampler = made(device.createSampler({}), "sampler");
        resources.frameGroup = made(
            device.createBindGroup({test_support::texturedFrameLayout(), {{0, resources.uniform}}}), "frame group");
        resources.materialGroup = made(
            device.createBindGroup({test_support::texturedMaterialLayout(), {{0, texture}, {1, sampler}}}),
            "material group");
        resources.staleGroup = made(
            device.createBindGroup({test_support::texturedMaterialLayout(), {{0, texture}, {1, sampler}}}),
            "stale group");
        device.destroy(resources.staleGroup);
        resources.orphanedGroup = made(
            device.createBindGroup({test_support::texturedMaterialLayout(), {{0, doomed}, {1, sampler}}}),
            "orphaned group");
        device.destroy(doomed);

        resources.ordinaryTexture = texture;
        resources.staleTexture = doomed;
        const auto makeTarget = [&device](const TextureFormat format, const uint32_t width, const uint32_t height,
                                          const uint32_t sampleCount) {
            return made(device.createTexture(renderTargetDescription(format, width, height, sampleCount)),
                        "render target");
        };
        resources.renderTarget = makeTarget(TextureFormat::R16G16B16A16Float, 16, 16, 4);
        resources.depthTexture = makeTarget(TextureFormat::Depth, 16, 16, 4);
        resources.widerDepth = makeTarget(TextureFormat::Depth, 32, 16, 4);
        resources.tallerDepth = makeTarget(TextureFormat::Depth, 16, 32, 4);
        resources.singleSampleDepth = makeTarget(TextureFormat::Depth, 16, 16, 1);
        resources.renderTargetGroup = made(
            device.createBindGroup(
                {test_support::texturedMaterialLayout(), {{0, resources.renderTarget}, {1, sampler}}}),
            "render target group");
        return resources;
    }

    // One misuse case: recorded in a frame (or, with afterEndFrame, once the frame has ended), it must send
    // exactly one Error message over the whole frame, or `errors` when it is a misuse that needs another first.
    struct ParityCase
    {
        const char *name;
        void (*record)(CommandList &commands, const ParityResources &resources);
        bool afterEndFrame = false;
        size_t errors = 1;
    };

    constexpr std::array<std::byte, 8> kPushConstants{};

    // Binds the textured pipeline and the quad's binding inside a pass.
    void bindTextured(CommandList &commands, const ParityResources &resources)
    {
        commands.bindPipeline(resources.texturedPipeline);
        commands.bindVertexBuffer(0, resources.vertices);
    }

    // Every CommandList and Binding state misuse case. Each case closes any pass it opens, but the one whose
    // misuse is the pass left open.
    const std::vector<ParityCase> &parityCases()
    {
        static const std::vector<ParityCase> cases{
            // Commands outside a pass.
            {"draw outside a pass", [](CommandList &c, const ParityResources &) { c.draw(3); }},
            {"drawIndexed outside a pass", [](CommandList &c, const ParityResources &) { c.drawIndexed(3); }},
            {"bindPipeline outside a pass",
             [](CommandList &c, const ParityResources &r) { c.bindPipeline(r.pipeline); }},
            {"bindVertexBuffer outside a pass",
             [](CommandList &c, const ParityResources &r) { c.bindVertexBuffer(0, r.vertices); }},
            {"bindIndexBuffer outside a pass",
             [](CommandList &c, const ParityResources &r) { c.bindIndexBuffer(r.indices, IndexType::Uint16); }},
            {"bindGroup outside a pass",
             [](CommandList &c, const ParityResources &r) { c.bindGroup(BindingSlot::Frame, r.frameGroup); }},
            {"pushConstants outside a pass",
             [](CommandList &c, const ParityResources &) { c.pushConstants(kPushConstants); }},
            {"endRendering while not rendering", [](CommandList &c, const ParityResources &) { c.endRendering(); }},

            // Scissor, barriers and beginRendering.
            {"setScissor with a negative x",
             [](CommandList &c, const ParityResources &) { c.setScissor(-1, 0, 4, 4); }},
            {"setScissor with a negative y",
             [](CommandList &c, const ParityResources &) { c.setScissor(0, -1, 4, 4); }},
            {"barrier from a state the image is not in",
             [](CommandList &c, const ParityResources &) {
                 c.barrier({SwapChainImage{}, ResourceState::ColorAttachment, ResourceState::Present});
             }},
            {"barrier to Undefined",
             [](CommandList &c, const ParityResources &) {
                 c.barrier({SwapChainImage{}, ResourceState::Undefined, ResourceState::Undefined});
             }},
            {"barrier moving the swap chain image to ShaderRead",
             [](CommandList &c, const ParityResources &) {
                 c.barrier({SwapChainImage{}, ResourceState::Undefined, ResourceState::ShaderRead});
             }},
            {"barrier moving the swap chain image to DepthAttachment",
             [](CommandList &c, const ParityResources &) {
                 c.barrier({SwapChainImage{}, ResourceState::Undefined, ResourceState::DepthAttachment});
             }},
            {"barrier moving the depth image to ColorAttachment",
             [](CommandList &c, const ParityResources &) {
                 c.barrier({SwapChainDepth{}, ResourceState::Undefined, ResourceState::ColorAttachment});
             }},
            {"barrier on a TestImage",
             [](CommandList &c, const ParityResources &) {
                 c.barrier({TestImage{1}, ResourceState::Undefined, ResourceState::ShaderRead});
             }},
            {"barrier inside a pass",
             [](CommandList &c, const ParityResources &) {
                 c.beginRendering(ColorTarget{});
                 c.barrier({SwapChainImage{}, ResourceState::ColorAttachment, ResourceState::ColorAttachment});
                 c.endRendering();
             }},
            {"beginRendering with a NaN clearDepth",
             [](CommandList &c, const ParityResources &) {
                 const DepthTarget bad{LoadOp::Clear, StoreOp::Store, std::nanf("")};
                 c.beginRendering(ColorTarget{}, &bad);
             }},
            {"beginRendering with a clearDepth above 1",
             [](CommandList &c, const ParityResources &) {
                 const DepthTarget bad{LoadOp::Clear, StoreOp::Store, 2.0f};
                 c.beginRendering(ColorTarget{}, &bad);
             }},
            {"beginRendering while rendering",
             [](CommandList &c, const ParityResources &) {
                 c.beginRendering(ColorTarget{});
                 c.beginRendering(ColorTarget{});
                 c.endRendering();
             }},
            {"endFrame with a pass left open",
             [](CommandList &c, const ParityResources &) { c.beginRendering(ColorTarget{}); }},

            // Pipelines.
            {"bindPipeline with a null handle",
             [](CommandList &c, const ParityResources &) {
                 c.beginRendering(ColorTarget{});
                 c.bindPipeline(PipelineHandle{});
                 c.endRendering();
             }},
            {"bindPipeline with a stale handle",
             [](CommandList &c, const ParityResources &r) {
                 c.beginRendering(ColorTarget{});
                 c.bindPipeline(r.stalePipeline);
                 c.endRendering();
             }},
            {"bindPipeline of a pipeline not made for the swap chain",
             [](CommandList &c, const ParityResources &r) {
                 c.beginRendering(ColorTarget{});
                 c.bindPipeline(r.texturePipeline);
                 c.endRendering();
             }},
            // The refused bindPipeline is its own misuse, so this case sends two messages.
            {"draw after a bindPipeline of a pipeline not made for the swap chain",
             [](CommandList &c, const ParityResources &r) {
                 c.beginRendering(ColorTarget{});
                 c.bindVertexBuffer(0, r.vertices);
                 c.bindPipeline(r.texturePipeline);
                 c.draw(3);
                 c.endRendering();
             },
             false, 2},
            {"bindPipeline using depth in a pass without depth",
             [](CommandList &c, const ParityResources &r) {
                 c.beginRendering(ColorTarget{});
                 c.bindPipeline(r.depthPipeline);
                 c.endRendering();
             }},
            {"bindPipeline not using depth in a pass with depth",
             [](CommandList &c, const ParityResources &r) {
                 const DepthTarget depth;
                 c.beginRendering(ColorTarget{}, &depth);
                 c.bindPipeline(r.pipeline);
                 c.endRendering();
             }},

            // Draws.
            {"draw with no pipeline bound",
             [](CommandList &c, const ParityResources &r) {
                 c.beginRendering(ColorTarget{});
                 c.bindVertexBuffer(0, r.vertices);
                 c.draw(3);
                 c.endRendering();
             }},
            {"drawIndexed with no pipeline bound",
             [](CommandList &c, const ParityResources &r) {
                 c.beginRendering(ColorTarget{});
                 c.bindIndexBuffer(r.indices, IndexType::Uint16);
                 c.drawIndexed(6);
                 c.endRendering();
             }},
            {"draw with the pipeline's vertex binding unbound",
             [](CommandList &c, const ParityResources &r) {
                 c.beginRendering(ColorTarget{});
                 c.bindPipeline(r.pipeline);
                 c.draw(3);
                 c.endRendering();
             }},
            {"drawIndexed with the pipeline's vertex binding unbound",
             [](CommandList &c, const ParityResources &r) {
                 c.beginRendering(ColorTarget{});
                 c.bindPipeline(r.pipeline);
                 c.bindIndexBuffer(r.indices, IndexType::Uint16);
                 c.drawIndexed(6);
                 c.endRendering();
             }},
            {"drawIndexed with no index buffer bound",
             [](CommandList &c, const ParityResources &r) {
                 c.beginRendering(ColorTarget{});
                 c.bindPipeline(r.pipeline);
                 c.bindVertexBuffer(0, r.vertices);
                 c.drawIndexed(6);
                 c.endRendering();
             }},
            {"draw with a pipeline from an earlier pass whose depth use differs from this pass's",
             [](CommandList &c, const ParityResources &r) {
                 c.beginRendering(ColorTarget{});
                 c.bindPipeline(r.pipeline);
                 c.bindVertexBuffer(0, r.vertices);
                 c.endRendering();
                 const DepthTarget depth;
                 c.beginRendering(ColorTarget{}, &depth);
                 c.draw(3);
                 c.endRendering();
             }},
            // The refused bindPipeline is its own misuse, so this case sends two messages.
            {"draw in a later pass after a refused bindPipeline",
             [](CommandList &c, const ParityResources &r) {
                 c.beginRendering(ColorTarget{});
                 c.bindVertexBuffer(0, r.vertices);
                 c.bindPipeline(r.depthPipeline);
                 c.endRendering();
                 const DepthTarget depth;
                 c.beginRendering(ColorTarget{}, &depth);
                 c.draw(3);
                 c.endRendering();
             },
             false, 2},
            {"draw with no group bound at a slot whose layout has bindings",
             [](CommandList &c, const ParityResources &r) {
                 c.beginRendering(ColorTarget{});
                 bindTextured(c, r);
                 c.bindGroup(BindingSlot::Frame, r.frameGroup);
                 c.pushConstants(kPushConstants);
                 c.draw(4);
                 c.endRendering();
             }},
            {"draw with the pipeline's push constants unset",
             [](CommandList &c, const ParityResources &r) {
                 c.beginRendering(ColorTarget{});
                 bindTextured(c, r);
                 c.bindGroup(BindingSlot::Frame, r.frameGroup);
                 c.bindGroup(BindingSlot::Material, r.materialGroup);
                 c.draw(4);
                 c.endRendering();
             }},

            // Draws that read past the end of a buffer: 1024 bytes of 12-byte vertices, 64 bytes of 2-byte indices.
            {"draw past the end of a per-vertex binding",
             [](CommandList &c, const ParityResources &r) {
                 c.beginRendering(ColorTarget{});
                 c.bindPipeline(r.pipeline);
                 c.bindVertexBuffer(0, r.vertices);
                 c.draw(86);
                 c.endRendering();
             }},
            {"draw past the end of a per-instance binding",
             [](CommandList &c, const ParityResources &r) {
                 c.beginRendering(ColorTarget{});
                 c.bindPipeline(r.instancePipeline);
                 c.bindVertexBuffer(0, r.vertices);
                 c.draw(3, 86);
                 c.endRendering();
             }},
            {"drawIndexed past the end of the index buffer",
             [](CommandList &c, const ParityResources &r) {
                 c.beginRendering(ColorTarget{});
                 c.bindPipeline(r.pipeline);
                 c.bindVertexBuffer(0, r.vertices);
                 c.bindIndexBuffer(r.indices, IndexType::Uint16);
                 c.drawIndexed(33);
                 c.endRendering();
             }},

            // Vertex and index buffers.
            {"bindVertexBuffer without BufferUsage::Vertex",
             [](CommandList &c, const ParityResources &r) {
                 c.beginRendering(ColorTarget{});
                 c.bindVertexBuffer(0, r.uniform);
                 c.endRendering();
             }},
            {"bindVertexBuffer at an offset at the buffer's size",
             [](CommandList &c, const ParityResources &r) {
                 c.beginRendering(ColorTarget{});
                 c.bindVertexBuffer(0, r.vertices, 1024);
                 c.endRendering();
             }},
            {"bindVertexBuffer at kMaxVertexBindings",
             [](CommandList &c, const ParityResources &r) {
                 c.beginRendering(ColorTarget{});
                 c.bindVertexBuffer(kMaxVertexBindings, r.vertices);
                 c.endRendering();
             }},
            {"bindVertexBuffer with a stale handle",
             [](CommandList &c, const ParityResources &r) {
                 c.beginRendering(ColorTarget{});
                 c.bindVertexBuffer(0, r.staleBuffer);
                 c.endRendering();
             }},
            {"bindIndexBuffer without BufferUsage::Index",
             [](CommandList &c, const ParityResources &r) {
                 c.beginRendering(ColorTarget{});
                 c.bindIndexBuffer(r.vertices, IndexType::Uint16);
                 c.endRendering();
             }},
            {"bindIndexBuffer at an offset past the buffer",
             [](CommandList &c, const ParityResources &r) {
                 c.beginRendering(ColorTarget{});
                 c.bindIndexBuffer(r.indices, IndexType::Uint16, 64);
                 c.endRendering();
             }},
            {"bindIndexBuffer at an offset that is not a multiple of the index size",
             [](CommandList &c, const ParityResources &r) {
                 c.beginRendering(ColorTarget{});
                 c.bindIndexBuffer(r.indices, IndexType::Uint32, 2);
                 c.endRendering();
             }},
            {"bindIndexBuffer with a stale handle",
             [](CommandList &c, const ParityResources &r) {
                 c.beginRendering(ColorTarget{});
                 c.bindIndexBuffer(r.staleBuffer, IndexType::Uint16);
                 c.endRendering();
             }},

            // Bind groups and push constants.
            {"bindGroup with no pipeline bound",
             [](CommandList &c, const ParityResources &r) {
                 c.beginRendering(ColorTarget{});
                 c.bindGroup(BindingSlot::Frame, r.frameGroup);
                 c.endRendering();
             }},
            {"bindGroup at a slot that is not a BindingSlot",
             [](CommandList &c, const ParityResources &r) {
                 c.beginRendering(ColorTarget{});
                 bindTextured(c, r);
                 c.bindGroup(static_cast<BindingSlot>(kBindingSlotCount), r.frameGroup);
                 c.endRendering();
             }},
            {"bindGroup with a null group",
             [](CommandList &c, const ParityResources &r) {
                 c.beginRendering(ColorTarget{});
                 bindTextured(c, r);
                 c.bindGroup(BindingSlot::Material, BindGroupHandle{});
                 c.endRendering();
             }},
            {"bindGroup with a stale group",
             [](CommandList &c, const ParityResources &r) {
                 c.beginRendering(ColorTarget{});
                 bindTextured(c, r);
                 c.bindGroup(BindingSlot::Material, r.staleGroup);
                 c.endRendering();
             }},
            {"bindGroup with a destroyed resource",
             [](CommandList &c, const ParityResources &r) {
                 c.beginRendering(ColorTarget{});
                 bindTextured(c, r);
                 c.bindGroup(BindingSlot::Material, r.orphanedGroup);
                 c.endRendering();
             }},
            {"bindGroup whose layout differs from the pipeline's at the slot",
             [](CommandList &c, const ParityResources &r) {
                 c.beginRendering(ColorTarget{});
                 bindTextured(c, r);
                 c.bindGroup(BindingSlot::Pass, r.materialGroup);
                 c.endRendering();
             }},
            {"pushConstants with no pipeline bound",
             [](CommandList &c, const ParityResources &) {
                 c.beginRendering(ColorTarget{});
                 c.pushConstants(kPushConstants);
                 c.endRendering();
             }},
            {"pushConstants of the wrong size",
             [](CommandList &c, const ParityResources &r) {
                 c.beginRendering(ColorTarget{});
                 bindTextured(c, r);
                 c.pushConstants(std::span(kPushConstants).first(4));
                 c.endRendering();
             }},

            // Textures as render targets. A pass that is refused is not open, so there is none to end.
            {"beginRendering to a stale texture",
             [](CommandList &c, const ParityResources &r) {
                 c.beginRendering(colorTo(r.staleTexture));
             }},
            {"beginRendering to a texture that is not a render target",
             [](CommandList &c, const ParityResources &r) {
                 c.beginRendering(colorTo(r.ordinaryTexture));
             }},
            {"beginRendering to a Depth texture as colour",
             [](CommandList &c, const ParityResources &r) {
                 c.beginRendering(colorTo(r.depthTexture));
             }},
            {"beginRendering to a stale texture as depth",
             [](CommandList &c, const ParityResources &r) {
                 const DepthTarget depth = depthTo(r.staleTexture);
                 c.beginRendering(colorTo(r.renderTarget), &depth);
             }},
            {"beginRendering to a texture that is not a render target as depth",
             [](CommandList &c, const ParityResources &r) {
                 const DepthTarget depth = depthTo(r.ordinaryTexture);
                 c.beginRendering(colorTo(r.renderTarget), &depth);
             }},
            {"beginRendering to a colour texture as depth",
             [](CommandList &c, const ParityResources &r) {
                 const DepthTarget depth = depthTo(r.renderTarget);
                 c.beginRendering(colorTo(r.renderTarget), &depth);
             }},
            {"beginRendering to a texture with the swap chain's depth image",
             [](CommandList &c, const ParityResources &r) {
                 const DepthTarget depth = depthTo(TextureHandle{});
                 c.beginRendering(colorTo(r.renderTarget), &depth);
             }},
            {"beginRendering to the swap chain image with a Depth texture",
             [](CommandList &c, const ParityResources &r) {
                 const DepthTarget depth = depthTo(r.depthTexture);
                 c.beginRendering(ColorTarget{}, &depth);
             }},
            {"beginRendering to textures of different widths",
             [](CommandList &c, const ParityResources &r) {
                 const DepthTarget depth = depthTo(r.widerDepth);
                 c.beginRendering(colorTo(r.renderTarget), &depth);
             }},
            {"beginRendering to textures of different heights",
             [](CommandList &c, const ParityResources &r) {
                 const DepthTarget depth = depthTo(r.tallerDepth);
                 c.beginRendering(colorTo(r.renderTarget), &depth);
             }},
            {"beginRendering to textures of different sample counts",
             [](CommandList &c, const ParityResources &r) {
                 const DepthTarget depth = depthTo(r.singleSampleDepth);
                 c.beginRendering(colorTo(r.renderTarget), &depth);
             }},
            {"barrier on a null texture",
             [](CommandList &c, const ParityResources &) {
                 c.barrier({TextureHandle{}, ResourceState::ShaderRead, ResourceState::ColorAttachment});
             }},
            {"barrier on a stale texture",
             [](CommandList &c, const ParityResources &r) {
                 c.barrier({r.staleTexture, ResourceState::ShaderRead, ResourceState::ColorAttachment});
             }},
            {"barrier on a texture that is not a render target",
             [](CommandList &c, const ParityResources &r) {
                 c.barrier({r.ordinaryTexture, ResourceState::ShaderRead, ResourceState::ColorAttachment});
             }},
            {"barrier moving a colour texture to DepthAttachment",
             [](CommandList &c, const ParityResources &r) {
                 c.barrier({r.renderTarget, ResourceState::ShaderRead, ResourceState::DepthAttachment});
             }},
            {"barrier moving a Depth texture to ColorAttachment",
             [](CommandList &c, const ParityResources &r) {
                 c.barrier({r.depthTexture, ResourceState::ShaderRead, ResourceState::ColorAttachment});
             }},
            {"barrier moving a texture to Present",
             [](CommandList &c, const ParityResources &r) {
                 c.barrier({r.renderTarget, ResourceState::ShaderRead, ResourceState::Present});
             }},
            {"barrier from a state the texture is not in",
             [](CommandList &c, const ParityResources &r) {
                 c.barrier({r.renderTarget, ResourceState::ColorAttachment, ResourceState::ShaderRead});
             }},
            {"bindPipeline of a pipeline not made for the texture",
             [](CommandList &c, const ParityResources &r) {
                 c.beginRendering(colorTo(r.renderTarget));
                 c.bindPipeline(r.pipeline);
                 c.endRendering();
             }},
            // The refused bindPipeline is its own misuse, so this case sends two messages.
            {"draw after a bindPipeline of a pipeline not made for the texture",
             [](CommandList &c, const ParityResources &r) {
                 c.beginRendering(colorTo(r.renderTarget));
                 c.bindVertexBuffer(0, r.vertices);
                 c.bindPipeline(r.pipeline);
                 c.draw(3);
                 c.endRendering();
             },
             false, 2},
            {"draw to a texture with a swap chain pipeline from an earlier pass",
             [](CommandList &c, const ParityResources &r) {
                 c.beginRendering(ColorTarget{});
                 c.bindPipeline(r.pipeline);
                 c.bindVertexBuffer(0, r.vertices);
                 c.endRendering();
                 c.beginRendering(colorTo(r.renderTarget));
                 c.draw(3);
                 c.endRendering();
             }},
            {"bindGroup with a texture drawn to and not back in ShaderRead",
             [](CommandList &c, const ParityResources &r) {
                 c.beginRendering(colorTo(r.renderTarget));
                 c.endRendering();
                 c.beginRendering(ColorTarget{});
                 bindTextured(c, r);
                 c.bindGroup(BindingSlot::Material, r.renderTargetGroup);
                 c.endRendering();
             }},

            // Every command after endFrame.
            {"barrier after endFrame",
             [](CommandList &c, const ParityResources &) {
                 c.barrier({SwapChainImage{}, ResourceState::Undefined, ResourceState::ColorAttachment});
             },
             true},
            {"beginRendering after endFrame",
             [](CommandList &c, const ParityResources &) { c.beginRendering(ColorTarget{}); }, true},
            {"endRendering after endFrame", [](CommandList &c, const ParityResources &) { c.endRendering(); }, true},
            {"setViewport after endFrame",
             [](CommandList &c, const ParityResources &) { c.setViewport(0, 0, 4, 4); }, true},
            {"setScissor after endFrame",
             [](CommandList &c, const ParityResources &) { c.setScissor(-1, 0, 4, 4); }, true},
            {"bindPipeline after endFrame",
             [](CommandList &c, const ParityResources &r) { c.bindPipeline(r.pipeline); }, true},
            {"bindVertexBuffer after endFrame",
             [](CommandList &c, const ParityResources &r) { c.bindVertexBuffer(0, r.vertices); }, true},
            {"bindIndexBuffer after endFrame",
             [](CommandList &c, const ParityResources &r) { c.bindIndexBuffer(r.indices, IndexType::Uint16); },
             true},
            {"bindGroup after endFrame",
             [](CommandList &c, const ParityResources &r) { c.bindGroup(BindingSlot::Frame, r.frameGroup); }, true},
            {"pushConstants after endFrame",
             [](CommandList &c, const ParityResources &) { c.pushConstants(kPushConstants); }, true},
            {"draw after endFrame", [](CommandList &c, const ParityResources &) { c.draw(3); }, true},
            {"drawIndexed after endFrame", [](CommandList &c, const ParityResources &) { c.drawIndexed(3); }, true},
        };
        return cases;
    }
} // namespace

// Acceptance (window test): each CommandList and Binding state misuse case, run once on a FakeDevice and once on this
// device in a frame of the same recording, sends exactly one Error message to each sink, and the two messages are
// equal.
TEST_F(VulkanDeviceWindowTest, EachMisuseSendsOneErrorEqualToAFakeDevicesMessage)
{
    const std::vector<std::byte> triangleCode = test_support::loadTestShader("test_triangle");
    const std::vector<std::byte> texturedCode = test_support::loadTestShader("test_textured");

    const MessageLog fakeLog;
    FakeDevice fake(DeviceDescription{"fake", false, fakeLog.sink()});
    const auto handles = window_->nativeWindow();
    ASSERT_TRUE(handles.has_value()) << handles.error().message;
    ASSERT_TRUE(fake.attachWindow(*handles, window_->pixelSize()).has_value());

    const ParityResources fakeResources = makeParityResources(fake, triangleCode, texturedCode);
    const ParityResources resources = makeParityResources(*device_, triangleCode, texturedCode);
    ASSERT_FALSE(HasFailure());
    ASSERT_TRUE(fakeLog.messages().empty()) << fakeLog.problems();
    ASSERT_TRUE(log_.messages().empty()) << log_.problems();

    // The texts of a log's messages, in order.
    const auto texts = [](const MessageLog &log) {
        std::vector<std::string> sent;
        for (const auto &message : log.messages())
        {
            sent.push_back(message.text);
        }
        return sent;
    };

    for (const ParityCase &parity : parityCases())
    {
        SCOPED_TRACE(parity.name);
        const auto fakeFrame = fake.beginFrame();
        ASSERT_TRUE(fakeFrame.has_value() && *fakeFrame != nullptr);
        (void)pumpEvents();
        const auto frame = device_->beginFrame();
        ASSERT_TRUE(frame.has_value() && *frame != nullptr);

        if (parity.afterEndFrame)
        {
            ASSERT_TRUE(fake.endFrame().has_value());
            ASSERT_TRUE(device_->endFrame().has_value());
        }
        parity.record(**fakeFrame, fakeResources);
        parity.record(**frame, resources);
        if (!parity.afterEndFrame)
        {
            ASSERT_TRUE(fake.endFrame().has_value());
            ASSERT_TRUE(device_->endFrame().has_value());
        }

        EXPECT_EQ(fakeLog.messages().size(), parity.errors) << fakeLog.problems();
        EXPECT_EQ(log_.messages().size(), parity.errors) << log_.problems();
        for (const MessageLog *const log : std::array<const MessageLog *, 2>{&fakeLog, &log_})
        {
            for (const auto &message : log->messages())
            {
                EXPECT_EQ(message.severity, Severity::Error) << message.text;
            }
        }
        EXPECT_EQ(texts(log_), texts(fakeLog));
        fakeLog.clear();
        log_.clear();
    }

    device_.reset();
    EXPECT_EQ(log_.problems(), "");
}

namespace
{
    // The window test's window with a device whose resource pools a test can ask, what draws a depth-tested triangle to
    // a texture of one or four samples, and what shows such a texture on the whole swap chain image.
    class VulkanDeviceRenderToTextureTest : public VulkanDeviceWindowTest
    {
    protected:
        // A colour texture and a Depth one of its size and sample count, and a group sampling the first.
        struct Textures
        {
            TextureHandle color;
            TextureHandle depth;
            BindGroupHandle group;
        };

        void SetUp() override
        {
            VulkanDeviceWindowTest::SetUp();
            if (HasFatalFailure())
            {
                return;
            }
            // The window is given to one swap chain at a time.
            device_.reset();
            auto device = DeviceImpl::create(DeviceDescription{"ngen_rhi_vulkan_tests", true, log_.sink()},
                                             WindowSupport::Expected);
            ASSERT_TRUE(device.has_value()) << device.error().message;
            impl_ = device->get();
            device_ = VulkanDeviceTestAccess::wrap(std::move(*device));
            const auto handles = window_->nativeWindow();
            ASSERT_TRUE(handles.has_value()) << handles.error().message;
            const auto attached = device_->attachWindow(*handles, window_->pixelSize());
            ASSERT_TRUE(attached.has_value()) << attached.error().message;

            const std::vector<std::byte> triangleCode = test_support::loadTestShader("test_triangle");
            GraphicsPipelineDescription triangle =
                test_support::testPipelineDescription(made(device_->createShader({triangleCode}), "triangle shader"));
            triangle.depth = DepthState{true, true};
            triangle.targets = {TextureTarget{TextureFormat::R16G16B16A16Float, 1},
                                TextureTarget{TextureFormat::R16G16B16A16Float, 4}};
            trianglePipeline_ = made(device_->createPipeline(triangle), "triangle pipeline");

            const std::vector<std::byte> samplingCode = test_support::loadTestShader("test_sample_2d");
            GraphicsPipelineDescription sampling =
                test_support::testPipelineDescription(made(device_->createShader({samplingCode}), "sampling shader"));
            sampling.groups[static_cast<uint32_t>(BindingSlot::Frame)] = test_support::texturedMaterialLayout();
            sampling.pushConstantSize = sizeof(kMiddle);
            samplingPipeline_ = made(device_->createPipeline(sampling), "sampling pipeline");

            vertices_ = made(device_->createBuffer({1024, BufferUsage::Vertex}), "vertices");
            ASSERT_TRUE(device_->writeBuffer(vertices_, 0, triangleAtDepth(0.5f)).has_value());
            sampler_ = made(device_->createSampler({}), "sampler");
            ASSERT_FALSE(HasFailure());
        }

        [[nodiscard]] TextureHandle makeTexture(const TextureFormat format, const uint32_t sampleCount) const
        {
            return made(device_->createTexture(renderTargetDescription(format, 256, 128, sampleCount)), "texture");
        }

        [[nodiscard]] Textures makeTextures(const uint32_t sampleCount) const
        {
            const TextureHandle color = makeTexture(TextureFormat::R16G16B16A16Float, sampleCount);
            return Textures{color, makeTexture(TextureFormat::Depth, sampleCount),
                            made(device_->createBindGroup({test_support::texturedMaterialLayout(),
                                                           {{0, color}, {1, sampler_}}}),
                                 "group")};
        }

        // Presents a frame that draws the triangle to the textures and samples the colour one in a swap chain pass, and
        // calls beforeEnd between the last endRendering and endFrame.
        template <typename BeforeEnd>
        void presentThrough(const Textures &textures, const BeforeEnd &beforeEnd) const
        {
            (void)pumpEvents();
            const auto frame = device_->beginFrame();
            ASSERT_TRUE(frame.has_value()) << frame.error().message;
            ASSERT_NE(*frame, nullptr);
            CommandList &commands = **frame;
            const DepthTarget depth = depthTo(textures.depth);
            commands.beginRendering(colorTo(textures.color), &depth);
            commands.bindPipeline(trianglePipeline_);
            commands.bindVertexBuffer(0, vertices_);
            commands.draw(3);
            commands.endRendering();
            commands.barrier({textures.color, ResourceState::ColorAttachment, ResourceState::ShaderRead});
            commands.beginRendering(ColorTarget{});
            commands.bindPipeline(samplingPipeline_);
            commands.bindVertexBuffer(0, vertices_);
            commands.bindGroup(BindingSlot::Frame, textures.group);
            commands.pushConstants(std::as_bytes(std::span(kMiddle)));
            commands.draw(3);
            commands.endRendering();
            beforeEnd();
            const auto ended = device_->endFrame();
            ASSERT_TRUE(ended.has_value()) << ended.error().message;
        }

        void presentThrough(const Textures &textures) const
        {
            presentThrough(textures, [] {});
        }

        static constexpr std::array<float, 4> kMiddle = {0.5f, 0.5f, 0.0f, 0.0f};

        DeviceImpl *impl_ = nullptr; // device_'s implementation
        PipelineHandle trianglePipeline_;
        PipelineHandle samplingPipeline_;
        BufferHandle vertices_;
        SamplerHandle sampler_;
    };
} // namespace

// Acceptance (window test): a depth-tested triangle drawn into a 256 x 128 texture of 1 and then of 4 samples, with a
// Depth texture of its kind, and sampled in a swap chain pass, presents 3 frames each with no Warning or Error, before
// and after a resize.
TEST_F(VulkanDeviceRenderToTextureTest, ATextureDrawnToAndSampledPresentsCleanlyAcrossAResize)
{
    const std::array<Textures, 2> kinds = {makeTextures(1), makeTextures(4)};
    const auto presentEach = [&] {
        for (const Textures &textures : kinds)
        {
            for (int i = 0; i < 3; ++i)
            {
                ASSERT_NO_FATAL_FAILURE(presentThrough(textures));
            }
        }
    };
    ASSERT_NO_FATAL_FAILURE(presentEach());
    ASSERT_NO_FATAL_FAILURE(resizeWindow(800, 600));
    ASSERT_NO_FATAL_FAILURE(presentEach());
    EXPECT_EQ(device_->swapChainSize(), pixelsFor(800, 600));

    device_.reset();
    EXPECT_EQ(log_.problems(), "");
}

// Acceptance (window test): so does a device that destroys the Depth texture between frames and draws with a new one.
TEST_F(VulkanDeviceRenderToTextureTest, ANewDepthTextureBetweenFramesPresentsCleanly)
{
    for (const uint32_t sampleCount : {1u, 4u})
    {
        SCOPED_TRACE(sampleCount);
        Textures textures = makeTextures(sampleCount);
        for (int i = 0; i < 4; ++i)
        {
            ASSERT_NO_FATAL_FAILURE(presentThrough(textures));
            device_->destroy(textures.depth);
            textures.depth = makeTexture(TextureFormat::Depth, sampleCount);
        }
        ASSERT_NO_FATAL_FAILURE(presentThrough(textures));
    }
    device_.reset();
    EXPECT_EQ(log_.problems(), "");
}

// Acceptance (window test): a frame that draws to a texture with a Depth one and destroys both before endFrame, and 4
// more frames, send no Warning or Error, and once they have finished and another has begun, framebufferCount() is what
// it was before the first. It is the frame's framebuffer until the frame has finished.
TEST_F(VulkanDeviceRenderToTextureTest, TexturesDestroyedInTheFrameThatDrawsToThemTakeTheirFramebufferWithThem)
{
    const DeviceResourcePools &resources = impl_->resources();
    const Textures kept = makeTextures(1);
    ASSERT_NO_FATAL_FAILURE(presentThrough(kept));
    const size_t before = resources.framebufferCount();
    ASSERT_EQ(before, 1u);

    for (const uint32_t sampleCount : {1u, 4u})
    {
        SCOPED_TRACE(sampleCount);
        const Textures doomed = makeTextures(sampleCount);
        ASSERT_NO_FATAL_FAILURE(presentThrough(doomed, [&] {
            device_->destroy(doomed.color);
            device_->destroy(doomed.depth);
        }));
        EXPECT_EQ(resources.framebufferCount(), before + 1);
        for (int i = 0; i < 4; ++i)
        {
            ASSERT_NO_FATAL_FAILURE(presentThrough(kept));
        }
        device_->waitIdle();
        ASSERT_NO_FATAL_FAILURE(presentThrough(kept, [&] { EXPECT_EQ(resources.framebufferCount(), before); }));
    }
    device_.reset();
    EXPECT_EQ(log_.problems(), "");
}
