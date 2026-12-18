// Spec: example. Behaviour changes go through it.
#pragma once

#include "../sprites/sprites.h"
#include "../support/scene.h"

#include <ngen/renderer/configuration.h>
#include <ngen/renderer/material.h>
#include <ngen/rhi/handle.h>

#include <cstddef>
#include <cstdint>
#include <vector>

namespace example
{
    // The compiled material, relative to the working directory.
    inline constexpr const char *kMeshMaterialPath = "shaders/mesh.spv";

    // The default configuration with depth in the Opaque stage, which the cube is drawn with.
    ngen::renderer::RendererConfiguration meshRendererConfiguration();

    // A cube turning in front of a fixed camera, lit by one directional light, with the sprites example's sprites
    // drawn over it in the UI stage.
    class Mesh final : public Scene
    {
    public:
        explicit Mesh(std::vector<std::byte> materialBytes);
        ~Mesh() override;

        // Creates the cube's vertex and index buffers and its material, then the sprites' resources.
        [[nodiscard]] std::expected<void, ngen::Error> create(ngen::rhi::Device &device,
                                                              ngen::renderer::Renderer &renderer) override;
        void draw(ngen::renderer::RenderList &list, ngen::platform::PixelSize size) const override;
        void destroy() noexcept override;

    private:
        std::vector<std::byte> materialBytes_;
        Sprites sprites_;
        ngen::rhi::Device *device_ = nullptr;
        ngen::renderer::Renderer *renderer_ = nullptr;
        ngen::renderer::StageId opaque_{};
        ngen::rhi::BufferHandle vertexBuffer_;
        ngen::rhi::BufferHandle indexBuffer_;
        ngen::renderer::MaterialHandle material_;
        uint64_t startNs_ = 0;
    };
} // namespace example
