// Spec: example-materials. Behaviour changes go through it.
#pragma once

#include "../support/scene.h"

#include <ngen/renderer/material.h>
#include <ngen/renderer/render_list.h>
#include <ngen/rhi/handle.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <vector>

namespace example
{
    // The compiled material, relative to the working directory.
    inline constexpr const char *kTileMaterialPath = "shaders/tile.spv";

    constexpr size_t kTileCount = 8;

    // How the example runs: 4 samples per pixel, depth in the Opaque and Transparent stages and a saved pipeline
    // cache; verbose when its one argument is --verbose. `argv` holds `argc` strings, the program's name first.
    [[nodiscard]] RunOptions materialsRunOptions(int argc, const char *const *argv);

    // Where tile `tile` (from 0, left to right, top row first) is, `seconds` after the scene was created.
    [[nodiscard]] ngen::renderer::Matrix4 tileWorld(size_t tile, float seconds);

    // Eight tiles in front of a checkered wall, one for each material setting to compare, drawn from one quad and one
    // SPIR-V.
    class Materials final : public Scene
    {
    public:
        explicit Materials(std::vector<std::byte> materialBytes);
        ~Materials() override;

        // Creates the quad's vertex and index buffers, then the wall's material and the tiles'.
        [[nodiscard]] std::expected<void, ngen::Error> create(ngen::rhi::Device &device,
                                                              ngen::renderer::Renderer &renderer) override;
        [[nodiscard]] std::expected<void, ngen::Error> draw(SceneFrame &frame,
                                                            ngen::platform::PixelSize size) override;
        [[nodiscard]] std::vector<SceneMaterial> materials() const override;
        void destroy() noexcept override;

    private:
        std::vector<std::byte> materialBytes_;
        ngen::rhi::Device *device_ = nullptr;
        ngen::renderer::Renderer *renderer_ = nullptr;
        ngen::renderer::StageId opaque_{};
        ngen::renderer::StageId transparent_{};
        ngen::rhi::BufferHandle vertexBuffer_;
        ngen::rhi::BufferHandle indexBuffer_;
        ngen::renderer::MaterialHandle wall_;
        std::array<ngen::renderer::MaterialHandle, kTileCount> tiles_;
        uint64_t startNs_ = 0;
    };
} // namespace example
