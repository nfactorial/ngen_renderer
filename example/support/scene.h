// Spec: example. Behaviour changes go through it.
#pragma once

#include <ngen/error.h>
#include <ngen/platform/window.h>
#include <ngen/renderer/material.h>
#include <ngen/renderer/material_layout.h>
#include <ngen/renderer/render_list.h>
#include <ngen/renderer/renderer.h>
#include <ngen/rhi/device.h>

#include <cstddef>
#include <cstdint>
#include <expected>
#include <span>
#include <string>
#include <vector>

namespace example
{
    // What a scene fills for one frame: the main stage list's request and the frame's render-to-texture actions, in
    // the order they are drawn. It is kept from frame to frame: every list keeps its storage, so a frame that adds as
    // much as an earlier one allocates nothing.
    class SceneFrame
    {
    public:
        ngen::renderer::RenderList list;

        // Appends an action with an empty list, for the scene to fill. The reference is valid until the next addAction.
        ngen::renderer::RenderToTextureAction &addAction(const ngen::renderer::StageListId stageList,
                                                         const ngen::rhi::TextureHandle color,
                                                         const ngen::rhi::TextureHandle depth = {})
        {
            if (actionCount_ == actions_.size())
            {
                actions_.emplace_back();
            }
            ngen::renderer::RenderToTextureAction &action = actions_[actionCount_++];
            action.stageList = stageList;
            action.color = color;
            action.depth = depth;
            action.list.clear();
            return action;
        }

        // In the order added.
        [[nodiscard]] std::span<const ngen::renderer::RenderToTextureAction> actions() const
        {
            return std::span(actions_).first(actionCount_);
        }

        // Empties the list and removes the actions.
        void clear()
        {
            list.clear();
            actionCount_ = 0;
        }

    private:
        // The first actionCount_ are the frame's; the rest are kept for their lists' storage.
        std::vector<ngen::renderer::RenderToTextureAction> actions_;
        size_t actionCount_ = 0;
    };

    // A live material of a scene, and what it was built from and with: kSource and kLayout of its layout header.
    struct SceneMaterial
    {
        ngen::renderer::MaterialHandle material;
        ngen::renderer::MaterialSource source;
        ngen::renderer::MaterialLayout layout;
    };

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

        // Adds the scene's draw items and sprites to a cleared frame. `size` is the window's pixel size when the frame
        // is drawn; a resource of the scene that depends on it is remade first when it has changed. A failure ends the
        // example.
        [[nodiscard]] virtual std::expected<void, ngen::Error> draw(SceneFrame &frame,
                                                                    ngen::platform::PixelSize size) = 0;

        // One of each group of the scene's live materials that share a shader, those of a scene it owns included, so
        // that their sources can be reloaded. Empty for a scene with no materials, before create and after destroy.
        [[nodiscard]] virtual std::vector<SceneMaterial> materials() const = 0;

        // Destroys what create made; safe after a failed or missing create, and when called twice. run calls it
        // before it destroys the renderer and device, which the scene's destructor (running in the caller) is too
        // late for; the destructor calls it as well.
        virtual void destroy() noexcept = 0;
    };

    // The default configuration with depth in the Opaque stage, which the examples' cubes are drawn with.
    [[nodiscard]] inline ngen::renderer::RendererConfiguration opaqueDepthConfiguration()
    {
        ngen::renderer::RendererConfiguration configuration;
        for (auto &stage : configuration.stages)
        {
            if (stage.name == "Opaque")
            {
                stage.depth = true;
            }
        }
        return configuration;
    }

    // What an example asks run for, where it differs from the defaults.
    struct RunOptions
    {
        ngen::renderer::RendererConfiguration renderer;
        // The device's samples per pixel.
        uint32_t sampleCount = 1;
        // A file in the examples' preference folder that the device's pipeline cache starts from, when it exists, and
        // is saved to when the frame loop ends without an error. Empty for none.
        std::string pipelineCacheFile;
        // Writes Info messages to stderr too: the device's, and one for each material reloaded.
        bool verbose = false;
    };

    // Runs one example: starts SDL, creates the window, the device and the renderer as `options` say, creates the
    // scene, runs the frame loop until the window is closed, shuts down in reverse order and returns the exit status
    // (0, or 1 after printing a failure once). Where ngen_material_reload is built, the frame loop reloads the scene's
    // materials when their sources are saved; a reload that fails goes to the device's message sink alone.
    [[nodiscard]] int run(Scene &scene, const RunOptions &options = {});
} // namespace example
