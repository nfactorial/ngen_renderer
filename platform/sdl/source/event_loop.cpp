// Spec: platform. Behaviour changes go through it.
#include <ngen/platform/event_loop.h>

#include <SDL3/SDL.h>

#include <string>
#include <thread>
#include <utility>
#include <vector>

namespace ngen::platform
{
    namespace
    {
        constexpr Sint32 kWaitMs = 100;

        using EventsCallback = std::function<std::expected<bool, ngen::Error>(std::span<const WindowEvent>)>;
        using FrameCallback = std::function<std::expected<FramePace, ngen::Error>()>;

        // The loop's state. The watch and the main loop run the same round(), so a frame drawn during a drag
        // sees exactly the events a normal round would.
        class EventLoop final
        {
        public:
            EventLoop(SdlWindow &window, const EventsCallback &onEvents, const FrameCallback &onFrame)
                : window_(window), onEvents_(onEvents), onFrame_(onFrame), thread_(std::this_thread::get_id())
            {
            }

            // Removes the watch if run() added it; removing one that was never added is harmless.
            ~EventLoop()
            {
                SDL_RemoveEventWatch(&EventLoop::watch, this);
            }
            EventLoop(const EventLoop &) = delete;
            EventLoop &operator=(const EventLoop &) = delete;

            [[nodiscard]] std::expected<void, ngen::Error> run()
            {
                if (!SDL_AddEventWatch(&EventLoop::watch, this))
                {
                    return std::unexpected(
                        makeError(ErrorCode::Internal, std::string("SDL_AddEventWatch failed: ") + SDL_GetError()));
                }
                while (!stopped_)
                {
                    pump();
                    if (stopped_)
                    {
                        break;
                    }
                    round();
                }
                return std::move(result_);
            }

        private:
            static bool SDLCALL watch(void *const userdata, SDL_Event *const event)
            {
                static_cast<EventLoop *>(userdata)->onWatchEvent(*event);
                return true;
            }

            // SDL runs watches on whichever thread pushes or generates an event; only the loop's own thread,
            // inside the pump, may run callbacks.
            void onWatchEvent(const SDL_Event &event)
            {
                if (event.type != SDL_EVENT_WINDOW_EXPOSED || event.window.windowID != SDL_GetWindowID(window_.sdlWindow()) ||
                    std::this_thread::get_id() != thread_ || !inPump_ || stopped_ || !window_.nativeWindow().has_value())
                {
                    return;
                }
                inPump_ = false; // a callback pushing EXPOSED must not start a round inside the round
                round();
                inPump_ = true;
            }

            void pump()
            {
                inPump_ = true;
                SDL_Event event;
                if (pace_ == FramePace::Wait && SDL_WaitEventTimeout(&event, kWaitMs))
                {
                    window_.handleEvent(event);
                }
                while (SDL_PollEvent(&event))
                {
                    window_.handleEvent(event);
                }
                inPump_ = false;
            }

            void round()
            {
                events_.clear();
                window_.pollEvents(events_);
                const auto keepGoing = onEvents_(events_);
                if (!keepGoing)
                {
                    stop(keepGoing.error());
                    return;
                }
                if (!*keepGoing)
                {
                    stopped_ = true;
                    return;
                }
                const auto pace = onFrame_();
                if (!pace)
                {
                    stop(pace.error());
                    return;
                }
                pace_ = *pace;
            }

            void stop(ngen::Error error)
            {
                stopped_ = true;
                result_ = std::unexpected(std::move(error));
            }

            SdlWindow &window_;
            const EventsCallback &onEvents_;
            const FrameCallback &onFrame_;
            const std::thread::id thread_;
            std::vector<WindowEvent> events_;
            FramePace pace_ = FramePace::Continue;
            bool inPump_ = false;
            bool stopped_ = false;
            std::expected<void, ngen::Error> result_;
        };
    } // namespace

    std::expected<void, ngen::Error> runEventLoop(SdlWindow &window, const EventsCallback &onEvents,
                                                  const FrameCallback &onFrame)
    {
        EventLoop loop(window, onEvents, onFrame);
        return loop.run();
    }
} // namespace ngen::platform
