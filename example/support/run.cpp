// Spec: example. Behaviour changes go through it.
#include "scene.h"

#include "draw_frame.h"
#include "failure.h"
#ifdef NGEN_EXAMPLE_MATERIAL_RELOAD
#include "material_reload.h"
#endif
#include "message_sink.h"
#include "pipeline_cache_file.h"

#include <ngen/error.h>
#include <ngen/platform/event_loop.h>
#include <ngen/platform/sdl_window.h>
#include <ngen/platform/window.h>
#include <ngen/renderer/renderer.h>
#include <ngen/rhi/device.h>
#include <ngen/rhi/vulkan/vulkan_device.h>

#include <SDL3/SDL.h>

#include <expected>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <utility>

namespace
{
    constexpr const char *kApplicationTitle = "nGen - Vulkan Test";
    constexpr uint32_t kWindowWidth = 640;
    constexpr uint32_t kWindowHeight = 480;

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

#ifdef NGEN_EXAMPLE_MATERIAL_RELOAD
    // Reloads the scene's materials when their sources are saved, reporting each reload to `sink`. It is destroyed
    // before the renderer whose materials it watches.
    class SceneReloading
    {
    public:
        // Watches the scene's materials, once it is created. A scene with none starts no reloader.
        [[nodiscard]] static std::expected<SceneReloading, ngen::Error> create(const example::Scene &scene,
                                                                               const ngen::rhi::MessageSink &sink)
        {
            SceneReloading reloading(sink);
            const auto materials = scene.materials();
            if (materials.empty())
            {
                return reloading;
            }
            auto reloader = ngen::renderer::MaterialReloader::create();
            if (!reloader)
            {
                return std::unexpected(std::move(reloader.error()));
            }
            for (const auto &material : materials)
            {
                if (auto watched = reloader->watch(material.material, material.source, material.layout); !watched)
                {
                    return std::unexpected(std::move(watched.error()));
                }
            }
            reloading.reloader_.emplace(std::move(*reloader));
            return reloading;
        }

        // Called before each frame is drawn.
        void update(ngen::renderer::MaterialStore &store)
        {
            if (reloader_)
            {
                example::reportReloads(reloader_->update(store), sink_);
            }
        }

    private:
        explicit SceneReloading(ngen::rhi::MessageSink sink) : sink_(std::move(sink))
        {
        }

        std::optional<ngen::renderer::MaterialReloader> reloader_;
        ngen::rhi::MessageSink sink_;
    };
#else
    // A build without ngen_material_reload reloads nothing.
    class SceneReloading
    {
    public:
        [[nodiscard]] static std::expected<SceneReloading, ngen::Error> create(const example::Scene &,
                                                                               const ngen::rhi::MessageSink &)
        {
            return SceneReloading{};
        }

        void update(ngen::renderer::MaterialStore &)
        {
        }
    };
#endif

    // Forwards the window's events to the device. Returns false once the window asks to close, which stops the loop.
    std::expected<bool, ngen::Error> forwardWindowEvents(ngen::platform::SdlWindow &window, ngen::rhi::Device &device,
                                                         const std::span<const ngen::platform::WindowEvent> events)
    {
        using Kind = ngen::platform::WindowEvent::Kind;

        bool running = true;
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

    // Runs the frame loop through the platform's event loop; the device waits idle after it ends, by closing or by
    // an error, before the caller destroys the scene and device.
    std::expected<void, ngen::Error> runFrameLoop(ngen::platform::SdlWindow &window, ngen::rhi::Device &device,
                                                  ngen::renderer::Renderer &renderer, example::Scene &scene,
                                                  SceneReloading &reloading)
    {
        example::SceneFrame frame;
        auto result = ngen::platform::runEventLoop(
            window,
            [&](const std::span<const ngen::platform::WindowEvent> events)
            { return forwardWindowEvents(window, device, events); },
            [&]() -> std::expected<ngen::platform::FramePace, ngen::Error>
            {
                reloading.update(renderer.materials());
                const auto step = example::drawFrame(scene, renderer, frame, window.pixelSize());
                if (!step)
                {
                    return std::unexpected(step.error());
                }
                return *step == example::FrameStep::Wait ? ngen::platform::FramePace::Wait
                                                         : ngen::platform::FramePace::Continue;
            });
        device.waitIdle();
        return result;
    }

    // Where `file` is in the examples' preference folder, which SDL creates.
    std::expected<std::string, ngen::Error> preferencePath(const std::string &file)
    {
        const std::unique_ptr<char, decltype(&SDL_free)> folder(SDL_GetPrefPath("ngen", "example"), &SDL_free);
        if (!folder)
        {
            return std::unexpected(ngen::makeError(ngen::ErrorCode::Internal,
                                                   std::string("SDL_GetPrefPath failed: ") + SDL_GetError()));
        }
        return folder.get() + file;
    }

    // Everything lives in this scope, so the scene and renderer are destroyed before the device and the device
    // before the window; the caller runs SDL_Quit after.
    std::expected<void, ngen::Error> runScene(example::Scene &scene, const example::RunOptions &options)
    {
        auto window = ngen::platform::SdlWindow::create({kApplicationTitle, kWindowWidth, kWindowHeight, true});
        if (!window)
        {
            return std::unexpected(std::move(window.error()));
        }

        ngen::rhi::DeviceDescription description;
        description.applicationName = kApplicationTitle;
        description.enableValidation = true;
        const ngen::rhi::MessageSink sink = example::makeMessageSink(options.verbose);
        description.messageSink = sink;
        description.sampleCount = options.sampleCount;
        std::string cachePath;
        if (!options.pipelineCacheFile.empty())
        {
            auto path = preferencePath(options.pipelineCacheFile);
            if (!path)
            {
                return std::unexpected(std::move(path.error()));
            }
            cachePath = std::move(*path);
            auto saved = example::readPipelineCacheFile(cachePath);
            if (!saved)
            {
                return std::unexpected(std::move(saved.error()));
            }
            description.pipelineCache = std::move(*saved);
        }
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

        auto renderer = ngen::renderer::Renderer::create(**device, options.renderer);
        if (!renderer)
        {
            return std::unexpected(std::move(renderer.error()));
        }

        const SceneGuard guard(scene);
        if (auto created = scene.create(**device, **renderer); !created)
        {
            return std::unexpected(std::move(created.error()));
        }

        auto reloading = SceneReloading::create(scene, sink);
        if (!reloading)
        {
            return std::unexpected(std::move(reloading.error()));
        }

        if (auto ran = runFrameLoop(**window, **device, **renderer, scene, *reloading); !ran || cachePath.empty())
        {
            return ran;
        }
        // The device is idle, and everything it made a pipeline for is still alive.
        const auto cache = (*device)->pipelineCacheData();
        if (!cache)
        {
            return std::unexpected(cache.error());
        }
        return example::writePipelineCacheFile(cachePath, *cache);
    }
} // namespace

namespace example
{
    int run(Scene &scene, const RunOptions &options)
    {
        if (!SDL_Init(SDL_INIT_VIDEO))
        {
            reportFailure((std::string("Failed to initialise SDL: ") + SDL_GetError()).c_str());
            return 1;
        }

        const auto result = runScene(scene, options);
        SDL_Quit();

        if (!result)
        {
            reportFailure(result.error().message.c_str());
            return 1;
        }
        return 0;
    }
} // namespace example
