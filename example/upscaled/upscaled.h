// Spec: example-upscaled. Behaviour changes go through it.
#pragma once

#include "../sprites/sprites.h"
#include "../support/geometry.h"
#include "../support/scene.h"

#include <ngen/error.h>
#include <ngen/platform/window.h>
#include <ngen/renderer/configuration.h>
#include <ngen/renderer/material.h>
#include <ngen/rhi/descriptions.h>
#include <ngen/rhi/handle.h>

#include <cstddef>
#include <cstdint>
#include <expected>
#include <span>
#include <vector>

namespace example
{
    // The compiled material, relative to the working directory.
    inline constexpr const char *kDieMaterialPath = "shaders/die.spv";

    // What the example's arguments ask for.
    struct UpscaledOptions
    {
        // The most each side of the scene's resolution may be.
        ngen::platform::PixelSize maximum = {ngen::rhi::kMaxTextureSize, ngen::rhi::kMaxTextureSize};
        // The scene's samples per pixel.
        uint32_t sampleCount = 1;
    };

    // The options `--max-size <width>x<height>` and `--samples <n>` give, the program's name not among `arguments`.
    // InvalidArgument, naming the argument, for a value it does not take, a missing one and any other argument.
    [[nodiscard]] std::expected<UpscaledOptions, ngen::Error> parseUpscaledOptions(
        std::span<const char *const> arguments);

    // The size the scene is drawn at: the window's, each side at least 1, or when that is over `maximum` on either side,
    // the largest of its shape within it, each side at least 1.
    [[nodiscard]] ngen::platform::PixelSize renderSize(ngen::platform::PixelSize window,
                                                       ngen::platform::PixelSize maximum);

    // The configuration the example's renderer needs: the default stages, and the texture stage list "Scene" of
    // `sampleCount` samples, which the die is drawn in.
    [[nodiscard]] ngen::renderer::RendererConfiguration upscaledConfiguration(uint32_t sampleCount);

    // A turning die drawn at renderSize of the window's size, stretched over the window by a sprite, with the sprites
    // example's sprites over it at the window's own resolution.
    class Upscaled final : public Scene
    {
    public:
        Upscaled(std::vector<std::byte> materialBytes, const UpscaledOptions &options);
        ~Upscaled() override;

        // Creates the die's buffers, the spots' texture, the sampler and the die's material, then the sprites'
        // resources. The renderer must have the "Scene" stage list of upscaledConfiguration() of the options' samples.
        [[nodiscard]] std::expected<void, ngen::Error> create(ngen::rhi::Device &device,
                                                              ngen::renderer::Renderer &renderer) override;
        // Makes the scene's textures when `size` calls for another render size than they have.
        [[nodiscard]] std::expected<void, ngen::Error> draw(SceneFrame &frame,
                                                            ngen::platform::PixelSize size) override;
        [[nodiscard]] std::vector<SceneMaterial> materials() const override;
        void destroy() noexcept override;

    private:
        // The textures the scene is drawn to.
        struct SizedResources
        {
            // The render size they were made for; {0, 0}, which no render size is, until both are made.
            ngen::platform::PixelSize size{0, 0};
            ngen::rhi::TextureHandle color;
            ngen::rhi::TextureHandle depth;
        };

        [[nodiscard]] std::expected<void, ngen::Error> createSized(ngen::platform::PixelSize size);
        void destroySized() noexcept;
        // The action that draws the die into the scene's textures, for a window of `window`.
        void addDie(SceneFrame &frame, ngen::platform::PixelSize window) const;

        std::vector<std::byte> materialBytes_;
        UpscaledOptions options_;
        Sprites sprites_;
        ngen::rhi::Device *device_ = nullptr;
        ngen::renderer::Renderer *renderer_ = nullptr;
        // "Scene" and its Opaque stage, and the main list's PostProcess stage.
        ngen::renderer::StageListId sceneList_{};
        ngen::renderer::StageId sceneOpaque_{};
        ngen::renderer::StageId postProcess_{};
        CubeBuffers die_;
        ngen::rhi::TextureHandle spots_;
        // The spots' sampler, and that of the sprite that shows the scene.
        ngen::rhi::SamplerHandle sampler_;
        ngen::renderer::MaterialHandle material_;
        SizedResources sized_;
        uint64_t startNs_ = 0;
    };
} // namespace example
