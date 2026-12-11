// Spec: example. Behaviour changes go through it.
#include "scene.h"

#include "failure.h"

#include <ngen/error.h>
#include <ngen/platform/sdl_window.h>
#include <ngen/platform/window.h>
#include <ngen/renderer/render_list.h>
#include <ngen/renderer/renderer.h>
#include <ngen/rhi/device.h>
#include <ngen/rhi/vulkan/vulkan_device.h>

#include <SDL3/SDL.h>

#include <expected>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace
{
    constexpr const char *kApplicationTitle = "nGen - Vulkan Test";
    constexpr uint32_t kWindowWidth = 640;
    constexpr uint32_t kWindowHeight = 480;
    constexpr Sint32 kIdleWaitMs = 100;

    // Destroys the scene's resources when the scope ends, which is before the renderer and device declared ahead of it.
    class SceneGuard
    {
    public:
        explicit SceneGuard(example::Scene &scene) : scene_(scene)
        {
        }
        ~SceneGuard()
        {
            scene_.destroy();
        }
        SceneGuard(const SceneGuard &) = delete;
        SceneGuard &operator=(const SceneGuard &) = delete;

    private:
        example::Scene &scene_;
    };

    // Clears the window's suspend handler when the scope ends, which is before the device the handler calls is destroyed.
    class SuspendHandlerGuard
    {
    public:
        SuspendHandlerGuard(ngen::platform::SdlWindow &window, ngen::rhi::Device &device) : window_(window)
        {
            // Runs inside SDL's event watch: on Android the thread blocks as soon as the watch returns, so the
            // device must drop its surface here and not from the frame loop.
            window_.setSuspendHandler(
                [&device]
                {
                    SDL_Log("suspend handler: calling onSuspended");
                    device.onSuspended();
                });
        }
        ~SuspendHandlerGuard()
        {
            window_.setSuspendHandler({});
        }
        SuspendHandlerGuard(const SuspendHandlerGuard &) = delete;
        SuspendHandlerGuard &operator=(const SuspendHandlerGuard &) = delete;

    private:
        ngen::platform::SdlWindow &window_;
    };

    // Drains the window's events into the device. Returns false once the window asks to close.
    std::expected<bool, ngen::Error> forwardWindowEvents(ngen::platform::SdlWindow &window, ngen::rhi::Device &device,
                                                         std::vector<ngen::platform::WindowEvent> &events)
    {
        using Kind = ngen::platform::WindowEvent::Kind;

        bool running = true;
        events.clear();
        window.pollEvents(events);
        for (const auto &event : events)
        {
            switch (event.kind)
            {
            case Kind::Resized:
                device.onResized(event.size);
                break;
            case Kind::Suspended:
                // The window's suspend handler has already called onSuspended.
                break;
            case Kind::Resumed:
            {
                // Handles from before the suspension are invalid, so fetch fresh ones.
                const auto handles = window.nativeWindow();
                if (!handles)
                {
                    return std::unexpected(handles.error());
                }
                if (auto resumed = device.onResumed(*handles, event.size); !resumed)
                {
                    return std::unexpected(std::move(resumed.error()));
                }
                break;
            }
            case Kind::CloseRequested:
                running = false;
                break;
            }
        }
        return running;
    }

    // Everything lives in this scope, so the scene and renderer are destroyed before the device and the device
    // before the window; the caller runs SDL_Quit after.
    std::expected<void, ngen::Error> runScene(example::Scene &scene, const ngen::renderer::RendererConfiguration &configuration)
    {
        auto window = ngen::platform::SdlWindow::create({kApplicationTitle, kWindowWidth, kWindowHeight, true});
        if (!window)
        {
            return std::unexpected(std::move(window.error()));
        }

        ngen::rhi::DeviceDescription description;
        description.applicationName = kApplicationTitle;
        description.enableValidation = true;
        auto device = ngen::rhi::vulkan::VulkanDevice::create(description, ngen::rhi::vulkan::WindowSupport::Expected);
        if (!device)
        {
            return std::unexpected(std::move(device.error()));
        }

        const auto handles = (*window)->nativeWindow();
        if (!handles)
        {
            return std::unexpected(handles.error());
        }
        if (auto attached = (*device)->attachWindow(*handles, (*window)->pixelSize()); !attached)
        {
            return std::unexpected(std::move(attached.error()));
        }

        const SuspendHandlerGuard suspendGuard(**window, **device);

        auto renderer = ngen::renderer::Renderer::create(**device, configuration);
        if (!renderer)
        {
            return std::unexpected(std::move(renderer.error()));
        }

        const SceneGuard guard(scene);
        if (auto created = scene.create(**device, **renderer); !created)
        {
            return std::unexpected(std::move(created.error()));
        }

        std::vector<ngen::platform::WindowEvent> events;
        ngen::renderer::RenderList list;
        bool idle = false; // the last frame was skipped or its surface lost, so wait for events instead of spinning
        for (;;)
        {
            SDL_Event event;
            if (idle && SDL_WaitEventTimeout(&event, kIdleWaitMs))
            {
                (*window)->handleEvent(event);
            }
            while (SDL_PollEvent(&event))
            {
                (*window)->handleEvent(event);
            }

            const auto running = forwardWindowEvents(**window, **device, events);
            if (!running)
            {
                return std::unexpected(running.error());
            }
            if (!*running)
            {
                break;
            }

            list.clear();
            scene.draw(list);
            const auto frame = (*renderer)->render(list);
            if (!frame && frame.error().code != ngen::ErrorCode::SurfaceLost)
            {
                return std::unexpected(frame.error());
            }
            // A lost surface is not a failure: the device has dropped it and draws nothing until onResumed.
            idle = !frame || *frame == ngen::renderer::FrameResult::Skipped;
        }

        (*device)->waitIdle();
        return {};
    }
} // namespace

namespace example
{
    int run(Scene &scene, const ngen::renderer::RendererConfiguration &configuration)
    {
        if (!SDL_Init(SDL_INIT_VIDEO))
        {
            reportFailure((std::string("Failed to initialise SDL: ") + SDL_GetError()).c_str());
            return 1;
        }

        const auto result = runScene(scene, configuration);
        SDL_Quit();

        if (!result)
        {
            reportFailure(result.error().message.c_str());
            return 1;
        }
        return 0;
    }
} // namespace example
