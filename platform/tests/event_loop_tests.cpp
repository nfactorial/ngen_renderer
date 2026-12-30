// Spec: platform. Behaviour changes go through it.
#include <ngen/platform/event_loop.h>
#include <ngen/platform/sdl_window.h>

#include <gtest/gtest.h>

#include <chrono>
#include <climits>
#include <functional>
#include <string>
#include <thread>
#include <vector>

using namespace ngen::platform;

namespace
{
    // The watch only draws while nativeWindow() returns handles, which the dummy driver has none of on
    // Windows, so the real driver is used where a platform has handles (as the Win32 window tests do).
    class EventLoopTest : public testing::Test
    {
    protected:
        void SetUp() override
        {
#if !defined(_WIN32) && !defined(__APPLE__)
            SDL_SetHint(SDL_HINT_VIDEO_DRIVER, "dummy");
#endif
            ASSERT_TRUE(SDL_Init(SDL_INIT_VIDEO)) << SDL_GetError();
            auto created = SdlWindow::create({"test", 320, 240});
            ASSERT_TRUE(created.has_value());
            window_ = std::move(*created);
            // Settle the events window creation raised, so no real EXPOSED reaches a test's pump.
            SDL_HideWindow(window_->sdlWindow());
            SDL_SyncWindow(window_->sdlWindow());
            SDL_PumpEvents();
            SDL_FlushEvents(0, UINT_MAX);
            std::vector<WindowEvent> discarded;
            window_->pollEvents(discarded);
        }

        void TearDown() override
        {
            window_.reset();
            SDL_Quit();
        }

        SDL_WindowID id() const
        {
            return SDL_GetWindowID(window_->sdlWindow());
        }

        static SDL_Event windowEvent(const Uint32 type, const SDL_WindowID id, const int data1 = 0, const int data2 = 0)
        {
            SDL_Event event{};
            event.type = type;
            event.window.windowID = id;
            event.window.data1 = data1;
            event.window.data2 = data2;
            return event;
        }

        // Queues an action from another thread; SDL runs it inside the next pump on the main thread, which is where
        // a live resize raises EXPOSED.
        void runInNextPump(std::function<void()> action)
        {
            action_ = std::move(action);
            std::thread queuer(
                [this]
                {
                    SDL_RunOnMainThread([](void *const userdata) { (*static_cast<std::function<void()> *>(userdata))(); },
                                        &action_, false);
                });
            queuer.join();
        }

        // Pushes EXPOSED for the window, with data1 = 1 to show the loop acts whatever it holds.
        void pushExposed() const
        {
            SDL_Event event = windowEvent(SDL_EVENT_WINDOW_EXPOSED, id(), 1);
            SDL_PushEvent(&event);
        }

        std::unique_ptr<SdlWindow> window_;
        std::function<void()> action_;
    };
} // namespace

TEST_F(EventLoopTest, StopFromFirstOnEventsNeverCallsOnFrame)
{
    int frames = 0;
    const auto result = runEventLoop(
        *window_, [](std::span<const WindowEvent>) -> std::expected<bool, ngen::Error> { return false; },
        [&frames]() -> std::expected<FramePace, ngen::Error>
        {
            ++frames;
            return FramePace::Continue;
        });

    EXPECT_TRUE(result.has_value());
    EXPECT_EQ(frames, 0);
}

TEST_F(EventLoopTest, ErrorFromThirdFrameIsReturnedAfterThreeRounds)
{
    int eventCalls = 0;
    int frames = 0;
    const auto result = runEventLoop(
        *window_,
        [&eventCalls](std::span<const WindowEvent>) -> std::expected<bool, ngen::Error>
        {
            ++eventCalls;
            return true;
        },
        [&frames]() -> std::expected<FramePace, ngen::Error>
        {
            if (++frames == 3)
            {
                return std::unexpected(ngen::makeError(ngen::ErrorCode::DeviceLost, "third frame failed"));
            }
            return FramePace::Continue;
        });

    ASSERT_FALSE(result.has_value());
    EXPECT_EQ(result.error().code, ngen::ErrorCode::DeviceLost);
    EXPECT_EQ(result.error().message, "third frame failed");
    EXPECT_EQ(eventCalls, 3);
    EXPECT_EQ(frames, 3);
}

TEST_F(EventLoopTest, ErrorFromOnEventsIsReturnedWithoutAFrame)
{
    int frames = 0;
    const auto result = runEventLoop(
        *window_,
        [](std::span<const WindowEvent>) -> std::expected<bool, ngen::Error>
        { return std::unexpected(ngen::makeError(ngen::ErrorCode::Internal, "events failed")); },
        [&frames]() -> std::expected<FramePace, ngen::Error>
        {
            ++frames;
            return FramePace::Continue;
        });

    ASSERT_FALSE(result.has_value());
    EXPECT_EQ(result.error().message, "events failed");
    EXPECT_EQ(frames, 0);
}

TEST_F(EventLoopTest, PixelSizeChangedPushedInOnFrameReachesTheNextOnEvents)
{
    std::vector<WindowEvent> seen;
    int round = 0;
    const auto result = runEventLoop(
        *window_,
        [&](const std::span<const WindowEvent> events) -> std::expected<bool, ngen::Error>
        {
            seen.insert(seen.end(), events.begin(), events.end());
            return ++round < 3;
        },
        [&]() -> std::expected<FramePace, ngen::Error>
        {
            SDL_Event event = windowEvent(SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED, id(), 800, 600);
            SDL_PushEvent(&event);
            return FramePace::Continue;
        });

    EXPECT_TRUE(result.has_value());
    // Pushed by round 1's frame and round 2's frame, so rounds 2 and 3 each see one.
    ASSERT_EQ(seen.size(), 2u);
    EXPECT_EQ(seen[0], (WindowEvent{WindowEvent::Kind::Resized, {800, 600}}));
    EXPECT_EQ(seen[1], (WindowEvent{WindowEvent::Kind::Resized, {800, 600}}));
}

TEST_F(EventLoopTest, ExposedPushedFromACallbackRunsNoExtraCallback)
{
    int eventCalls = 0;
    int frames = 0;
    const auto result = runEventLoop(
        *window_,
        [&](std::span<const WindowEvent>) -> std::expected<bool, ngen::Error>
        {
            ++eventCalls;
            SDL_Event event = windowEvent(SDL_EVENT_WINDOW_EXPOSED, id());
            SDL_PushEvent(&event);
            return eventCalls < 2;
        },
        [&]() -> std::expected<FramePace, ngen::Error>
        {
            ++frames;
            SDL_Event event = windowEvent(SDL_EVENT_WINDOW_EXPOSED, id());
            SDL_PushEvent(&event);
            return FramePace::Continue;
        });

    EXPECT_TRUE(result.has_value());
    EXPECT_EQ(eventCalls, 2);
    EXPECT_EQ(frames, 1);
}

TEST_F(EventLoopTest, ExposedAfterTheLoopReturnedCallsNeitherCallback)
{
    int calls = 0;
    int round = 0;
    const auto result = runEventLoop(
        *window_,
        [&](std::span<const WindowEvent>) -> std::expected<bool, ngen::Error>
        {
            ++calls;
            return ++round < 2;
        },
        [&]() -> std::expected<FramePace, ngen::Error>
        {
            ++calls;
            return FramePace::Continue;
        });
    ASSERT_TRUE(result.has_value());
    const int before = calls;

    SDL_Event event = windowEvent(SDL_EVENT_WINDOW_EXPOSED, id());
    SDL_PushEvent(&event);

    EXPECT_EQ(calls, before);
}

TEST_F(EventLoopTest, ExposedInThePumpDrawsAFrameAndCallbacksPushingItRunNothingExtra)
{
    std::vector<std::string> order;
    runInNextPump(
        [&]
        {
            order.push_back("pump");
            pushExposed();
            order.push_back("pushed");
        });

    int round = 0;
    const auto result = runEventLoop(
        *window_,
        [&](std::span<const WindowEvent>) -> std::expected<bool, ngen::Error>
        {
            order.push_back("events");
            pushExposed();
            return ++round < 2;
        },
        [&]() -> std::expected<FramePace, ngen::Error>
        {
            order.push_back("frame");
            pushExposed();
            return FramePace::Continue;
        });

    EXPECT_TRUE(result.has_value());
    // The watch's round (events, frame) runs inside the push, then the loop's own round; the EXPOSED the
    // callbacks push start nothing.
    const std::vector<std::string> expected{"pump", "events", "frame", "pushed", "events"};
    EXPECT_EQ(order, expected);
}

TEST_F(EventLoopTest, StopMetByTheWatchEndsTheLoopWithNoFurtherCallback)
{
    std::vector<std::string> order;
    runInNextPump(
        [&]
        {
            order.push_back("pump");
            pushExposed();
            order.push_back("pushed");
        });

    const auto result = runEventLoop(
        *window_,
        [&](std::span<const WindowEvent>) -> std::expected<bool, ngen::Error>
        {
            order.push_back("events");
            return false;
        },
        [&]() -> std::expected<FramePace, ngen::Error>
        {
            order.push_back("frame");
            return FramePace::Continue;
        });

    EXPECT_TRUE(result.has_value());
    const std::vector<std::string> expected{"pump", "events", "pushed"};
    EXPECT_EQ(order, expected);
}

TEST_F(EventLoopTest, ExposedWhileSuspendedDrawsNothing)
{
    SDL_Event background{};
    background.type = SDL_EVENT_WILL_ENTER_BACKGROUND;
    SDL_PushEvent(&background);

    std::vector<std::string> order;
    runInNextPump(
        [&]
        {
            order.push_back("pump");
            pushExposed();
            order.push_back("pushed");
        });

    int round = 0;
    const auto result = runEventLoop(
        *window_,
        [&](std::span<const WindowEvent>) -> std::expected<bool, ngen::Error>
        {
            order.push_back("events");
            return ++round < 2;
        },
        [&]() -> std::expected<FramePace, ngen::Error>
        {
            order.push_back("frame");
            return FramePace::Continue;
        });

    EXPECT_TRUE(result.has_value());
    // No callback runs inside the push; the loop's own round follows.
    const std::vector<std::string> expected{"pump", "pushed", "events", "frame", "events"};
    EXPECT_EQ(order, expected);
}

namespace
{
    // Runs two rounds; the first frame pushes CLOSE_REQUESTED for the window and returns the given pace, and the
    // second round's onEvents records what the polled event became.
    std::vector<WindowEvent> eventsSeenAfterPushedClose(SdlWindow &window, const FramePace pace)
    {
        std::vector<WindowEvent> seen;
        int round = 0;
        const auto result = runEventLoop(
            window,
            [&](const std::span<const WindowEvent> events) -> std::expected<bool, ngen::Error>
            {
                seen.insert(seen.end(), events.begin(), events.end());
                return ++round < 2;
            },
            [&]() -> std::expected<FramePace, ngen::Error>
            {
                SDL_Event event{};
                event.type = SDL_EVENT_WINDOW_CLOSE_REQUESTED;
                event.window.windowID = SDL_GetWindowID(window.sdlWindow());
                SDL_PushEvent(&event);
                return pace;
            });
        EXPECT_TRUE(result.has_value());
        return seen;
    }
} // namespace

TEST_F(EventLoopTest, PolledEventsReachHandleEventAfterAContinueFrame)
{
    const std::vector<WindowEvent> seen = eventsSeenAfterPushedClose(*window_, FramePace::Continue);
    ASSERT_EQ(seen.size(), 1u);
    EXPECT_EQ(seen[0], (WindowEvent{WindowEvent::Kind::CloseRequested, {0, 0}}));
}

TEST_F(EventLoopTest, WaitedEventReachesHandleEventAfterAWaitFrame)
{
    const std::vector<WindowEvent> seen = eventsSeenAfterPushedClose(*window_, FramePace::Wait);
    ASSERT_EQ(seen.size(), 1u);
    EXPECT_EQ(seen[0], (WindowEvent{WindowEvent::Kind::CloseRequested, {0, 0}}));
}

TEST_F(EventLoopTest, WaitFrameBlocksTheNextRoundForTheTimeoutAndContinueDoesNot)
{
    const auto elapsedAfterFrame = [this](const FramePace pace)
    {
        std::chrono::steady_clock::time_point frameEnd;
        std::chrono::steady_clock::duration elapsed{};
        int round = 0;
        const auto result = runEventLoop(
            *window_,
            [&](std::span<const WindowEvent>) -> std::expected<bool, ngen::Error>
            {
                if (++round == 2)
                {
                    elapsed = std::chrono::steady_clock::now() - frameEnd;
                    return false;
                }
                return true;
            },
            [&]() -> std::expected<FramePace, ngen::Error>
            {
                frameEnd = std::chrono::steady_clock::now();
                return pace;
            });
        EXPECT_TRUE(result.has_value());
        return std::chrono::duration_cast<std::chrono::milliseconds>(elapsed);
    };

    EXPECT_GE(elapsedAfterFrame(FramePace::Wait).count(), 90);
    EXPECT_LT(elapsedAfterFrame(FramePace::Continue).count(), 90);
}
