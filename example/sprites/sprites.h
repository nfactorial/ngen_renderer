// Spec: example-sprites. Behaviour changes go through it.
#pragma once

#include "../support/scene.h"

#include <ngen/rhi/handle.h>

#include <expected>
#include <vector>

namespace example
{
    // Three sprites in the UI stage: two generated 8 x 8 textures and the sampler they share.
    class Sprites final : public Scene
    {
    public:
        Sprites() = default;
        ~Sprites() override;

        // Creates the checkerboard and stripes textures, fills them, and creates the sampler.
        [[nodiscard]] std::expected<void, ngen::Error> create(ngen::rhi::Device &device,
                                                              ngen::renderer::Renderer &renderer) override;
        [[nodiscard]] std::expected<void, ngen::Error> draw(SceneFrame &frame,
                                                            ngen::platform::PixelSize size) override;
        [[nodiscard]] std::vector<SceneMaterial> materials() const override;
        void destroy() noexcept override;

    private:
        ngen::rhi::Device *device_ = nullptr;
        ngen::renderer::StageId ui_{};
        ngen::rhi::TextureHandle checkerboard_;
        ngen::rhi::TextureHandle stripes_;
        ngen::rhi::SamplerHandle sampler_;
    };
} // namespace example
