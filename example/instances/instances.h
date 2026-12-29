// Spec: example-instances. Behaviour changes go through it.
#pragma once

#include "../support/geometry.h"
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
    inline constexpr const char *kCubeMaterialPath = "shaders/cube.spv";

    constexpr size_t kInstanceColumns = 12;
    constexpr size_t kInstanceRows = 8;
    constexpr size_t kInstanceCount = kInstanceColumns * kInstanceRows;
    constexpr size_t kPatternCount = 4;

    // How the example runs: 4 samples per pixel and depth in the Opaque stage.
    [[nodiscard]] RunOptions instancesRunOptions();

    // Where cube `cube` (from 0, left to right, top row first) is, `seconds` after the scene was created.
    [[nodiscard]] ngen::renderer::Matrix4 instanceWorld(size_t cube, float seconds);

    // A grid of turning cubes, each an instance of one material with its own colour, roughness and texture.
    class Instances final : public Scene
    {
    public:
        explicit Instances(std::vector<std::byte> materialBytes);
        ~Instances() override;

        // Creates the cube's vertex and index buffers, the patterns and their sampler, then the cubes' materials.
        [[nodiscard]] std::expected<void, ngen::Error> create(ngen::rhi::Device &device,
                                                              ngen::renderer::Renderer &renderer) override;
        [[nodiscard]] std::expected<void, ngen::Error> draw(SceneFrame &frame,
                                                            ngen::platform::PixelSize size) override;
        [[nodiscard]] std::vector<SceneMaterial> materials() const override;
        void destroy() noexcept override;

    private:
        // Makes each cube's material as an instance of `base`.
        [[nodiscard]] std::expected<void, ngen::Error> createCubes(ngen::renderer::MaterialHandle base);

        std::vector<std::byte> materialBytes_;
        ngen::rhi::Device *device_ = nullptr;
        ngen::renderer::Renderer *renderer_ = nullptr;
        ngen::renderer::StageId opaque_{};
        CubeBuffers cube_;
        std::array<ngen::rhi::TextureHandle, kPatternCount> patterns_;
        ngen::rhi::SamplerHandle sampler_;
        std::array<ngen::renderer::MaterialHandle, kInstanceCount> cubes_;
        uint64_t startNs_ = 0;
    };
} // namespace example
