// Spec: example-photometric. Behaviour changes go through it.
#pragma once

#include "../support/geometry.h"
#include "../support/scene.h"

#include <ngen/renderer/configuration.h>
#include <ngen/renderer/lighting.h>
#include <ngen/renderer/material.h>
#include <ngen/renderer/tone_mapper.h>
#include <ngen/rhi/handle.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <optional>
#include <vector>

namespace example
{
    // The compiled material, relative to the working directory.
    inline constexpr const char *kIvoryMaterialPath = "shaders/ivory.spv";

    // The configuration the photometric example's renderer needs: the default stages, and the texture stage list
    // "View", which each of the two views of the die is drawn in.
    [[nodiscard]] ngen::renderer::RendererConfiguration photometricConfiguration();

    // One turning die drawn twice, side by side: on the left in sunlight, on the right in a dark room by a bulb, each
    // view with its own exposure and tone mapped onto its half of the window.
    class Photometric final : public Scene
    {
    public:
        explicit Photometric(std::vector<std::byte> materialBytes);
        ~Photometric() override;

        // Creates the die's buffers, the spots' texture and its sampler, the die's material and the tone mapper. The
        // renderer must have the "View" stage list of photometricConfiguration().
        [[nodiscard]] std::expected<void, ngen::Error> create(ngen::rhi::Device &device,
                                                              ngen::renderer::Renderer &renderer) override;
        // Makes the textures that follow the window's size, and the tone mapper's groups naming them, when `size`
        // calls for others.
        [[nodiscard]] std::expected<void, ngen::Error> draw(SceneFrame &frame,
                                                            ngen::platform::PixelSize size) override;
        [[nodiscard]] std::vector<SceneMaterial> materials() const override;
        void destroy() noexcept override;

    private:
        // The textures of one view size and the tone mapper's groups that name them.
        struct SizedResources
        {
            // The size of a view they were made for; {0, 0}, which no view is, until all are made.
            ngen::platform::PixelSize size{0, 0};
            ngen::rhi::TextureHandle sun;
            ngen::rhi::TextureHandle room;
            ngen::rhi::TextureHandle depth;
            ngen::rhi::BindGroupHandle sunGroup;
            ngen::rhi::BindGroupHandle roomGroup;
        };

        [[nodiscard]] std::expected<void, ngen::Error> createMaterial();
        [[nodiscard]] std::expected<void, ngen::Error> createSized(ngen::platform::PixelSize size);
        void destroySized() noexcept;
        // An action that draws the die, placed by `world`, into `color` under one light.
        void addView(SceneFrame &frame, ngen::rhi::TextureHandle color, const std::array<float, 3> &ambient,
                     float ev100, const ngen::renderer::Light &light, const ngen::renderer::Matrix4 &world) const;
        // The main list's item that tone maps a view's group over `area` of the window.
        [[nodiscard]] std::expected<void, ngen::Error> addToneMapped(SceneFrame &frame,
                                                                     ngen::rhi::BindGroupHandle group,
                                                                     const std::array<float, 4> &area) const;

        std::vector<std::byte> materialBytes_;
        ngen::rhi::Device *device_ = nullptr;
        ngen::renderer::Renderer *renderer_ = nullptr;
        // "View" and its Opaque stage, and the main list's PostProcess stage.
        ngen::renderer::StageListId view_{};
        ngen::renderer::StageId viewOpaque_{};
        ngen::renderer::StageId postProcess_{};
        CubeBuffers die_;
        ngen::rhi::TextureHandle spots_;
        ngen::rhi::SamplerHandle sampler_;
        ngen::renderer::MaterialHandle material_;
        std::optional<ngen::renderer::ToneMapper> toneMapper_;
        SizedResources sized_;
        uint64_t startNs_ = 0;
    };
} // namespace example
