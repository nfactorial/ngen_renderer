// Spec: platform. Behaviour changes go through it.
#pragma once

#include <ngen/platform/window.h>

#include <SDL3/SDL.h>

#include <cstdint>
#include <expected>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace ngen::platform
{
    struct WindowDescription
    {
        std::string title;
        uint32_t width;
        uint32_t height;
        bool resizable = true;
    };

    // The SDL3 implementation of Window. It owns the SDL window; SDL itself stays initialised by
    // the application.
    class SdlWindow final : public Window
    {
    public:
        // Requires SDL_Init(SDL_INIT_VIDEO) to have succeeded.
        [[nodiscard]] static std::expected<std::unique_ptr<SdlWindow>, ngen::Error>
        create(const WindowDescription &description);

        ~SdlWindow() override;
        SdlWindow(const SdlWindow &) = delete;
        SdlWindow &operator=(const SdlWindow &) = delete;

        // The SDL window, for games that use SDL directly.
        [[nodiscard]] SDL_Window *sdlWindow() const;

        // The application passes every SDL event it polls; those about this window become
        // WindowEvents for pollEvents.
        // SDL_EVENT_WILL_ENTER_BACKGROUND, SDL_EVENT_DID_ENTER_FOREGROUND and SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED
        // are ignored here: the window takes them from the event watch it adds itself.
        void handleEvent(const SDL_Event &event);

        // Called when the application is about to lose its native window, from inside the event watch on the
        // thread pumping SDL's events and before the watch returns; on Android SDL blocks that
        // thread as soon as the watch returns, so a handler that releases the surface must run here. An empty
        // function (the default) calls nothing. Call it only from the thread that pumps SDL's events: the watch reads
        // the handler on that thread without synchronisation.
        void setSuspendHandler(std::function<void()> handler);

        [[nodiscard]] std::expected<NativeWindow, ngen::Error> nativeWindow() const override;
        [[nodiscard]] PixelSize pixelSize() const override;
        void pollEvents(std::vector<WindowEvent> &events) override;

    private:
        // The internal overload of create that takes the event-watch registration (sdl_window_internal.h).
        friend std::expected<std::unique_ptr<SdlWindow>, ngen::Error>
        createWith(const WindowDescription &description, bool(SDLCALL *addEventWatch)(SDL_EventFilter, void *));

        SdlWindow(SDL_Window *window, SDL_MetalView metalView);

        static bool SDLCALL eventWatch(void *userdata, SDL_Event *event);
        void handleWatchedEvent(const SDL_Event &event);

        SDL_Window *window_;
        SDL_MetalView metalView_; // null except on Apple
        bool suspended_ = false;
        std::vector<WindowEvent> pending_;
        std::function<void()> suspendHandler_;
    };
} // namespace ngen::platform
