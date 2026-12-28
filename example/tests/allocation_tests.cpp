// Spec: example. Behaviour changes go through it.
// The heap allocations of a warmed-up frame of the instances, mesh and post effects scenes, on a real Vulkan device
// without validation, presenting to a real SDL window. Built on Windows alone and run in RelWithDebInfo: Debug
// containers allocate for themselves, and naming where an allocation was made needs debug information.
// Labelled gpu and allocation.
#include "../instances/instances.h"
#include "../mesh/mesh.h"
#include "../post_effects/post_effects.h"
#include "../support/draw_frame.h"
#include "../support/shader.h"

#include <ngen/platform/event_loop.h>
#include <ngen/platform/sdl_window.h>
#include <ngen/renderer/renderer.h>
#include <ngen/rhi/vulkan/vulkan_device.h>

#include <SDL3/SDL.h>
#include <gtest/gtest.h>

#include <algorithm>
#include <cctype>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <expected>
#include <filesystem>
#include <iostream>
#include <malloc.h>
#include <memory>
#include <new>
#include <span>
#include <stacktrace>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace
{
    // Set only on the test's thread, and only while a counted frame is drawn.
    thread_local bool counting = false;

    // Where each counted allocation of the current frame was made, one entry for each.
    std::vector<std::stacktrace> allocations;

    // Capturing and storing a place allocates too, so counting is off while it happens.
    void noteAllocation() noexcept
    {
        if (!counting)
        {
            return;
        }
        counting = false;
        allocations.push_back(std::stacktrace::current());
        counting = true;
    }

    void *allocate(const std::size_t size) noexcept
    {
        noteAllocation();
        return std::malloc(size == 0 ? 1 : size);
    }

    void *allocate(const std::size_t size, const std::align_val_t alignment) noexcept
    {
        noteAllocation();
        return _aligned_malloc(size == 0 ? 1 : size, static_cast<std::size_t>(alignment));
    }

    // What the throwing forms of operator new do with a failed allocation.
    void *orThrow(void *const memory)
    {
        if (memory == nullptr)
        {
            throw std::bad_alloc();
        }
        return memory;
    }
} // namespace

// Every replaceable form, so that none reaches the library's own and goes uncounted or is freed by the wrong function.
void *operator new(const std::size_t size) { return orThrow(allocate(size)); }
void *operator new[](const std::size_t size) { return orThrow(allocate(size)); }
void *operator new(const std::size_t size, const std::align_val_t alignment)
{
    return orThrow(allocate(size, alignment));
}
void *operator new[](const std::size_t size, const std::align_val_t alignment)
{
    return orThrow(allocate(size, alignment));
}
void *operator new(const std::size_t size, const std::nothrow_t &) noexcept { return allocate(size); }
void *operator new[](const std::size_t size, const std::nothrow_t &) noexcept { return allocate(size); }
void *operator new(const std::size_t size, const std::align_val_t alignment, const std::nothrow_t &) noexcept
{
    return allocate(size, alignment);
}
void *operator new[](const std::size_t size, const std::align_val_t alignment, const std::nothrow_t &) noexcept
{
    return allocate(size, alignment);
}

void operator delete(void *const memory) noexcept { std::free(memory); }
void operator delete[](void *const memory) noexcept { std::free(memory); }
void operator delete(void *const memory, std::size_t) noexcept { std::free(memory); }
void operator delete[](void *const memory, std::size_t) noexcept { std::free(memory); }
void operator delete(void *const memory, const std::nothrow_t &) noexcept { std::free(memory); }
void operator delete[](void *const memory, const std::nothrow_t &) noexcept { std::free(memory); }
void operator delete(void *const memory, std::align_val_t) noexcept { _aligned_free(memory); }
void operator delete[](void *const memory, std::align_val_t) noexcept { _aligned_free(memory); }
void operator delete(void *const memory, std::size_t, std::align_val_t) noexcept { _aligned_free(memory); }
void operator delete[](void *const memory, std::size_t, std::align_val_t) noexcept { _aligned_free(memory); }
void operator delete(void *const memory, std::align_val_t, const std::nothrow_t &) noexcept { _aligned_free(memory); }
void operator delete[](void *const memory, std::align_val_t, const std::nothrow_t &) noexcept { _aligned_free(memory); }

namespace
{
    using ngen::platform::FramePace;
    using ngen::platform::SdlWindow;
    using ngen::platform::WindowEvent;

    constexpr std::size_t kInstancesLimit = 0;
    constexpr std::size_t kMeshLimit = 3;
    constexpr std::size_t kPostEffectsLimit = 10;

    constexpr std::size_t kWarmUpFrames = 100;
    constexpr std::size_t kCountedFrames = 20;
    // A window that keeps presenting nothing fails the test rather than hanging it.
    constexpr std::size_t kMaxSkippedFrames = 100;

    // A path in the form two spellings of one Windows file compare equal in.
    std::string comparable(const std::string &path)
    {
        std::string result = std::filesystem::path(path).lexically_normal().generic_string();
        std::ranges::transform(result, result.begin(),
                               [](const unsigned char c) { return static_cast<char>(std::tolower(c)); });
        return result;
    }

    // The innermost frame of `trace` that is in ngen's own sources: the function, file and line that allocated, past
    // the operator new above and the standard library.
    std::string place(const std::stacktrace &trace)
    {
        const std::string sources = comparable(NGEN_TEST_SOURCE_DIR) + "/";
        const std::string thisFile = comparable(__FILE__);
        for (const auto &entry : trace)
        {
            const std::string file = comparable(entry.source_file());
            if (file.starts_with(sources) && !file.starts_with(sources + "build/") && file != thisFile)
            {
                return entry.description() + " at " + entry.source_file() + ":" + std::to_string(entry.source_line());
            }
        }
        return "outside ngen's sources:\n" + std::to_string(trace);
    }

    std::string places(const std::span<const std::stacktrace> traces)
    {
        std::string text;
        for (std::size_t index = 0; index < traces.size(); ++index)
        {
            text += "\n  " + std::to_string(index + 1) + ": " + place(traces[index]);
        }
        return text;
    }

    // Whether the allocation was made inside Renderer::render, by the renderer or by what it calls.
    bool madeInRender(const std::stacktrace &trace)
    {
        return std::ranges::any_of(trace, [](const std::stacktrace_entry &entry) {
            return entry.description().contains("ngen::renderer::Renderer::render");
        });
    }

    // A counter that misses allocations would pass any limit, so each test first shows that every form of operator new
    // is counted while counting is on, and none while it is off. The operators are called directly, because a
    // new-expression may be optimised away.
    void expectEveryFormCounted()
    {
        constexpr std::size_t kSize = 16;
        constexpr std::align_val_t kAlignment{64};

        allocations.clear();
        counting = true;
        void *const plain = ::operator new(kSize);
        void *const array = ::operator new[](kSize);
        void *const aligned = ::operator new(kSize, kAlignment);
        void *const alignedArray = ::operator new[](kSize, kAlignment);
        void *const quiet = ::operator new(kSize, std::nothrow);
        void *const quietArray = ::operator new[](kSize, std::nothrow);
        void *const quietAligned = ::operator new(kSize, kAlignment, std::nothrow);
        void *const quietAlignedArray = ::operator new[](kSize, kAlignment, std::nothrow);
        counting = false;
        EXPECT_EQ(allocations.size(), 8u);

        void *const uncounted = ::operator new(kSize);
        EXPECT_EQ(allocations.size(), 8u);

        ::operator delete(plain);
        ::operator delete[](array);
        ::operator delete(aligned, kAlignment);
        ::operator delete[](alignedArray, kAlignment);
        ::operator delete(quiet, std::nothrow);
        ::operator delete[](quietArray, std::nothrow);
        ::operator delete(quietAligned, kAlignment, std::nothrow);
        ::operator delete[](quietAlignedArray, kAlignment, std::nothrow);
        ::operator delete(uncounted);
        allocations.clear();
    }

    std::vector<std::byte> compiled(const char *const path)
    {
        auto bytes = example::loadShader(path);
        EXPECT_TRUE(bytes.has_value()) << (bytes.has_value() ? "" : bytes.error().message);
        return std::move(bytes).value_or(std::vector<std::byte>{});
    }

    // One example's scene in a window of the examples' size, on a device and renderer set up as its options say.
    class ExampleAllocations : public ::testing::Test
    {
    protected:
        void SetUp() override
        {
            ASSERT_TRUE(SDL_Init(SDL_INIT_VIDEO)) << SDL_GetError();
        }

        // In reverse order of creation, and the check for messages last, so an error while releasing fails the test.
        void TearDown() override
        {
            if (device_)
            {
                device_->waitIdle();
            }
            scene_.reset();
            renderer_.reset();
            device_.reset();
            window_.reset();
            SDL_Quit();
            EXPECT_TRUE(problems_.empty()) << problems_.front();
        }

        // Draws the warm-up frames, then fails when one of the counted frames allocates more than `limit` times.
        void expectFramesWithin(const std::string_view name, std::unique_ptr<example::Scene> scene,
                                const example::RunOptions &options, const std::size_t limit)
        {
            expectEveryFormCounted();
            scene_ = std::move(scene);
            ASSERT_NO_FATAL_FAILURE(create(options));
            ASSERT_NO_FATAL_FAILURE(expectRenderRecognised());

            example::SceneFrame frame;
            std::vector<std::stacktrace> worst;
            std::size_t presented = 0;
            std::size_t skipped = 0;
            const auto result = ngen::platform::runEventLoop(
                *window_,
                [&](const std::span<const WindowEvent> events) -> std::expected<bool, ngen::Error>
                {
                    for (const auto &event : events)
                    {
                        if (event.kind == WindowEvent::Kind::Resized)
                        {
                            device_->onResized(event.size);
                        }
                        else if (event.kind == WindowEvent::Kind::CloseRequested)
                        {
                            return std::unexpected(ngen::makeError(ngen::ErrorCode::Internal,
                                                                   "the window was closed before the count ended"));
                        }
                    }
                    return presented < kWarmUpFrames + kCountedFrames;
                },
                [&]() -> std::expected<FramePace, ngen::Error>
                {
                    const auto size = window_->pixelSize();
                    allocations.clear();
                    counting = presented >= kWarmUpFrames;
                    const auto step = example::drawFrame(*scene_, *renderer_, frame, size);
                    // One allocation that is known, recorded only on a counted frame, so that a frame that is never
                    // counted cannot pass for one that allocates nothing.
                    ::operator delete(::operator new(1));
                    counting = false;

                    if (!step)
                    {
                        return std::unexpected(step.error());
                    }
                    if (*step == example::FrameStep::Wait)
                    {
                        if (++skipped > kMaxSkippedFrames)
                        {
                            return std::unexpected(ngen::makeError(ngen::ErrorCode::Internal,
                                                                   "too many frames were not presented"));
                        }
                        return FramePace::Wait;
                    }
                    if (allocations.size() > worst.size())
                    {
                        worst.swap(allocations);
                    }
                    ++presented;
                    return FramePace::Continue;
                });
            ASSERT_TRUE(result.has_value()) << result.error().message;
            ASSERT_EQ(presented, kWarmUpFrames + kCountedFrames);
            ASSERT_FALSE(worst.empty()) << "no frame was counted";
            // The known allocation, always a frame's last, is not one of the frame's own.
            worst.pop_back();

            std::cout << name << " scene: at most " << worst.size() << " allocations in a counted frame, limit " << limit
                      << '\n';
            EXPECT_LE(worst.size(), limit)
                << name << " scene: " << worst.size() << " allocations in a frame, above its limit of " << limit
                << places(worst);

            std::erase_if(worst, [](const std::stacktrace &trace) { return !madeInRender(trace); });
            EXPECT_TRUE(worst.empty()) << name << " scene: " << worst.size() << " allocations inside Renderer::render"
                                       << places(worst);
        }

    private:
        // Looking for render in the places would find none if they did not name it, so each test first shows that an
        // allocation made there is known for one: a refused frame's, of its error's text.
        void expectRenderRecognised()
        {
            ngen::renderer::RenderList refused;
            refused.setCamera(ngen::renderer::StageId{UINT32_MAX}, {});
            allocations.clear();
            counting = true;
            const bool drawn = renderer_->render(refused).has_value();
            counting = false;
            EXPECT_FALSE(drawn);
            ASSERT_FALSE(allocations.empty());
            EXPECT_TRUE(madeInRender(allocations.front())) << places(allocations);
            allocations.clear();
        }

        void create(const example::RunOptions &options)
        {
            auto window = SdlWindow::create({"nGen - Vulkan Test", 640, 480, true});
            ASSERT_TRUE(window.has_value()) << window.error().message;
            window_ = std::move(*window);

            ngen::rhi::DeviceDescription description;
            description.applicationName = "example_allocation_tests";
            description.messageSink = [this](const ngen::rhi::Severity severity, const std::string_view text)
            {
                if (severity != ngen::rhi::Severity::Info)
                {
                    problems_.emplace_back(text);
                }
            };
            description.sampleCount = options.sampleCount;
            auto device =
                ngen::rhi::vulkan::VulkanDevice::create(description, ngen::rhi::vulkan::WindowSupport::Expected);
            ASSERT_TRUE(device.has_value()) << device.error().message;
            device_ = std::move(*device);
            const auto handles = window_->nativeWindow();
            ASSERT_TRUE(handles.has_value()) << handles.error().message;
            const auto attached = device_->attachWindow(*handles, window_->pixelSize());
            ASSERT_TRUE(attached.has_value()) << attached.error().message;

            auto renderer = ngen::renderer::Renderer::create(*device_, options.renderer);
            ASSERT_TRUE(renderer.has_value()) << renderer.error().message;
            renderer_ = std::move(*renderer);
            const auto created = scene_->create(*device_, *renderer_);
            ASSERT_TRUE(created.has_value()) << created.error().message;
        }

        std::vector<std::string> problems_;
        std::unique_ptr<SdlWindow> window_;
        std::unique_ptr<ngen::rhi::Device> device_;
        std::unique_ptr<ngen::renderer::Renderer> renderer_;
        std::unique_ptr<example::Scene> scene_;
    };

    TEST_F(ExampleAllocations, InstancesFrameStaysWithinItsLimit)
    {
        expectFramesWithin("instances",
                           std::make_unique<example::Instances>(compiled(NGEN_TEST_CUBE_MATERIAL_PATH)),
                           example::instancesRunOptions(), kInstancesLimit);
    }

    TEST_F(ExampleAllocations, MeshFrameStaysWithinItsLimit)
    {
        expectFramesWithin("mesh", std::make_unique<example::Mesh>(compiled(NGEN_TEST_MESH_MATERIAL_PATH)),
                           {.renderer = example::meshConfiguration()}, kMeshLimit);
    }

    TEST_F(ExampleAllocations, PostEffectsFrameStaysWithinItsLimit)
    {
        expectFramesWithin("post effects",
                           std::make_unique<example::PostEffects>(compiled(NGEN_TEST_GLOW_MATERIAL_PATH),
                                                                  compiled(NGEN_TEST_POST_EFFECTS_SHADER_PATH)),
                           {.renderer = example::postEffectsConfiguration()}, kPostEffectsLimit);
    }
} // namespace
