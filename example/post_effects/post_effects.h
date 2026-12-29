// Spec: example-post-effects. Behaviour changes go through it.
#pragma once

#include "../sprites/sprites.h"
#include "../support/geometry.h"
#include "../support/scene.h"

#include <ngen/renderer/configuration.h>
#include <ngen/renderer/material.h>
#include <ngen/rhi/descriptions.h>
#include <ngen/rhi/handle.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <span>
#include <vector>

namespace example
{
    // The compiled material and effects' shader, relative to the working directory.
    inline constexpr const char *kGlowMaterialPath = "shaders/glow.spv";
    inline constexpr const char *kPostEffectsShaderPath = "shaders/post_effects.spv";

    constexpr size_t kGlowCubeCount = 5;

    // The configuration the example's renderer needs: the default stages, and the texture stage lists "Scene", which the
    // cubes are drawn in, and "Effect", which the effects that draw to textures are.
    [[nodiscard]] ngen::renderer::RendererConfiguration postEffectsConfiguration();

    // The pipeline that draws one effect over the whole of a `target`: the module's `vertexMain` and `fragmentEntry`,
    // with the renderer's Frame group, a Material group of a sampler then `textures` textures, and 16 bytes of push
    // constants.
    [[nodiscard]] ngen::rhi::GraphicsPipelineDescription effectPipelineDescription(ngen::rhi::ShaderHandle shader,
                                                                                   const char *fragmentEntry,
                                                                                   uint32_t textures,
                                                                                   ngen::rhi::PipelineTarget target);

    // Five cubes turning in a row, two of them glowing, drawn into a high-dynamic-range texture, then bloomed and tone
    // mapped onto the window by the example's own full-screen draws, with the sprites example's sprites over the result.
    class PostEffects final : public Scene
    {
    public:
        PostEffects(std::vector<std::byte> materialBytes, std::vector<std::byte> effectBytes);
        ~PostEffects() override;

        // Creates the cube's vertex and index buffers, the effects' shader, pipelines and sampler, the cubes' materials,
        // then the sprites' resources. The renderer must have the stage lists of postEffectsConfiguration().
        [[nodiscard]] std::expected<void, ngen::Error> create(ngen::rhi::Device &device,
                                                              ngen::renderer::Renderer &renderer) override;
        // Makes the textures that follow the window's size, and the groups naming them, when `size` calls for others.
        [[nodiscard]] std::expected<void, ngen::Error> draw(SceneFrame &frame,
                                                            ngen::platform::PixelSize size) override;
        [[nodiscard]] std::vector<SceneMaterial> materials() const override;
        void destroy() noexcept override;

    private:
        // The textures of one window size and the effects' groups that name them.
        struct SizedResources
        {
            // The window's size they were made for; {0, 0}, which no size is taken as, until all are made.
            ngen::platform::PixelSize size{0, 0};
            ngen::rhi::TextureHandle scene;
            ngen::rhi::TextureHandle sceneDepth;
            ngen::rhi::TextureHandle bloomA;
            ngen::rhi::TextureHandle bloomB;
            ngen::rhi::BindGroupHandle bright;
            ngen::rhi::BindGroupHandle blurAcross;
            ngen::rhi::BindGroupHandle blurDown;
            ngen::rhi::BindGroupHandle toneMap;
        };

        [[nodiscard]] std::expected<void, ngen::Error> createEffects();
        [[nodiscard]] std::expected<void, ngen::Error> createMaterials();
        [[nodiscard]] std::expected<void, ngen::Error> createSized(ngen::platform::PixelSize size);
        [[nodiscard]] std::expected<ngen::rhi::TextureHandle, ngen::Error> createTarget(ngen::platform::PixelSize size,
                                                                                        ngen::rhi::TextureFormat format,
                                                                                        uint32_t sampleCount);
        [[nodiscard]] std::expected<ngen::rhi::BindGroupHandle, ngen::Error> createGroup(
            std::span<const ngen::rhi::TextureHandle> textures);
        void destroySized() noexcept;
        void addCubes(SceneFrame &frame) const;
        [[nodiscard]] std::expected<void, ngen::Error> addEffects(SceneFrame &frame) const;

        std::vector<std::byte> materialBytes_;
        std::vector<std::byte> effectBytes_;
        Sprites sprites_;
        ngen::rhi::Device *device_ = nullptr;
        ngen::renderer::Renderer *renderer_ = nullptr;
        // "Scene" and its Opaque stage, "Effect" and its stage, and the main list's PostProcess stage.
        ngen::renderer::StageListId sceneList_{};
        ngen::renderer::StageId sceneStage_{};
        ngen::renderer::StageListId effectList_{};
        ngen::renderer::StageId effectStage_{};
        ngen::renderer::StageId postProcess_{};
        CubeBuffers cube_;
        ngen::rhi::ShaderHandle shader_;
        ngen::rhi::PipelineHandle brightPipeline_;
        ngen::rhi::PipelineHandle blurPipeline_;
        ngen::rhi::PipelineHandle toneMapPipeline_;
        ngen::rhi::SamplerHandle sampler_;
        // Cube 0's material is the one the others are instances of.
        std::array<ngen::renderer::MaterialHandle, kGlowCubeCount> cubes_;
        SizedResources sized_;
        uint64_t startNs_ = 0;
    };
} // namespace example
