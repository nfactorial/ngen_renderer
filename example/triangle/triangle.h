// Spec: example-triangle. Behaviour changes go through it.
#pragma once

#include "../support/scene.h"

#include <ngen/rhi/handle.h>

#include <cstddef>
#include <expected>
#include <vector>

namespace example
{
    // The compiled shader, relative to the working directory; on Android, resolved in the APK's assets.
    inline constexpr const char *kTriangleShaderPath = "shaders/triangle.spv";

    // A vertex-coloured triangle, drawn as one draw item in the Opaque stage.
    class Triangle final : public Scene
    {
    public:
        explicit Triangle(std::vector<std::byte> shaderBytes);
        ~Triangle() override;

        // Creates the vertex buffer, shader and pipeline from the compiled shader's bytes. The pipeline declares the
        // renderer's frame group layout at BindingSlot::Frame.
        [[nodiscard]] std::expected<void, ngen::Error> create(ngen::rhi::Device &device,
                                                              ngen::renderer::Renderer &renderer) override;
        [[nodiscard]] std::expected<void, ngen::Error> draw(SceneFrame &frame,
                                                            ngen::platform::PixelSize size) override;
        [[nodiscard]] std::vector<SceneMaterial> materials() const override;
        void destroy() noexcept override;

    private:
        std::vector<std::byte> shaderBytes_;
        ngen::rhi::Device *device_ = nullptr;
        ngen::renderer::StageId opaque_{};
        ngen::rhi::BufferHandle vertexBuffer_;
        ngen::rhi::ShaderHandle shader_;
        ngen::rhi::PipelineHandle pipeline_;
    };
} // namespace example
