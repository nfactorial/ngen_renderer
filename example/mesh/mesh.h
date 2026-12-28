// Spec: example-mesh. Behaviour changes go through it.
#pragma once

#include "../sprites/sprites.h"
#include "../support/scene.h"

#include <ngen/renderer/configuration.h>
#include <ngen/renderer/material.h>
#include <ngen/rhi/handle.h>

#include <cstddef>
#include <cstdint>
#include <expected>
#include <vector>

namespace example
{
    // The compiled material, relative to the working directory.
    inline constexpr const char *kMeshMaterialPath = "shaders/mesh.spv";

    // The configuration the mesh example's renderer needs: opaqueDepthConfiguration() and the texture stage list
    // "Die view", which the die's second view is drawn in.
    [[nodiscard]] ngen::renderer::RendererConfiguration meshConfiguration();

    // A die with glowing spots turning in front of a fixed camera, lit by one directional light, with the sprites
    // example's sprites drawn over it in the UI stage, and after them a sprite showing the same die from another camera.
    // It is the cube with a second UV set, which gives each face its own cell of the spots' texture.
    class Mesh final : public Scene
    {
    public:
        explicit Mesh(std::vector<std::byte> materialBytes);
        ~Mesh() override;

        // Creates the die's vertex and index buffers, the spots' texture and its sampler, the textures the second view
        // is drawn to and the die's material, then the sprites' resources. The renderer must have the "Die view" stage
        // list, as one of meshConfiguration() does.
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
        ngen::renderer::StageId ui_{};
        // "Die view" and its Opaque stage.
        ngen::renderer::StageListId view_{};
        ngen::renderer::StageId viewOpaque_{};
        ngen::rhi::BufferHandle vertexBuffer_;
        ngen::rhi::BufferHandle indexBuffer_;
        ngen::rhi::TextureHandle spots_;
        ngen::rhi::SamplerHandle sampler_;
        ngen::rhi::TextureHandle viewColor_;
        ngen::rhi::TextureHandle viewDepth_;
        ngen::renderer::MaterialHandle material_;
        uint64_t startNs_ = 0;
    };
} // namespace example
