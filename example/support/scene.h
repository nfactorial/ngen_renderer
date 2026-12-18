// Spec: example. Behaviour changes go through it.
#pragma once

#include <ngen/error.h>
#include <ngen/platform/window.h>
#include <ngen/renderer/render_list.h>
#include <ngen/renderer/renderer.h>
#include <ngen/rhi/device.h>

#include <expected>

namespace example
{
    // What one example draws. example::run owns the window, device and renderer; the scene owns its own resources.
    class Scene
    {
    public:
        Scene() = default;
        Scene(const Scene &) = delete;
        Scene &operator=(const Scene &) = delete;
        virtual ~Scene() = default;

        // Creates the scene's resources with the device and looks up the renderer's stages it draws in. The scene
        // keeps the device, so it must be destroyed (or destroy() called) before the device is.
        [[nodiscard]] virtual std::expected<void, ngen::Error> create(ngen::rhi::Device &device,
                                                                      ngen::renderer::Renderer &renderer) = 0;

        // Adds the scene's draw items and sprites to a cleared list. `size` is the window's pixel size when the frame
        // is drawn.
        virtual void draw(ngen::renderer::RenderList &list, ngen::platform::PixelSize size) const = 0;

        // Destroys what create made; safe after a failed or missing create, and when called twice. run calls it
        // before it destroys the renderer and device, which the scene's destructor (running in the caller) is too
        // late for; the destructor calls it as well.
        virtual void destroy() noexcept = 0;
    };

    // Runs one example: starts SDL, creates the window, the device and the renderer with `configuration`, creates the
    // scene, runs the frame loop until the window is closed, shuts down in reverse order and returns the exit status
    // (0, or 1 after printing a failure once).
    [[nodiscard]] int run(Scene &scene, const ngen::renderer::RendererConfiguration &configuration = {});
} // namespace example
