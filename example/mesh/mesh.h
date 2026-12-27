// Spec: example-mesh. Behaviour changes go through it.
#pragma once

#include "../sprites/sprites.h"
#include "../support/scene.h"

#include <ngen/renderer/material.h>
#include <ngen/rhi/handle.h>

#include <cstddef>
#include <cstdint>
#include <vector>

namespace example
{
    // The compiled material, relative to the working directory.
    inline constexpr const char *kMeshMaterialPath = "shaders/mesh.spv";

    // A die with glowing spots turning in front of a fixed camera, lit by one directional light, with the sprites
    // example's sprites drawn over it in the UI stage. It is the cube with a second UV set, which gives each face its
    // own cell of the spots' texture.
    class Mesh final : public Scene
    {
    public:
        explicit Mesh(std::vector<std::byte> materialBytes);
        ~Mesh() override;

        // Creates the die's vertex and index buffers, the spots' texture and its sampler and the die's material, then
        // the sprites' resources.
        [[nodiscard]] std::expected<void, ngen::Error> create(ngen::rhi::Device &device,
                                                              ngen::renderer::Renderer &renderer) override;
        [[nodiscard]] std::expected<void, ngen::Error> draw(SceneFrame &frame,
                                                            ngen::platform::PixelSize size) override;
        void destroy() noexcept override;

    private:
        std::vector<std::byte> materialBytes_;
        Sprites sprites_;
        ngen::rhi::Device *device_ = nullptr;
        ngen::renderer::Renderer *renderer_ = nullptr;
        ngen::renderer::StageId opaque_{};
        ngen::rhi::BufferHandle vertexBuffer_;
        ngen::rhi::BufferHandle indexBuffer_;
        ngen::rhi::TextureHandle spots_;
        ngen::rhi::SamplerHandle sampler_;
        ngen::renderer::MaterialHandle material_;
        uint64_t startNs_ = 0;
    };
} // namespace example
