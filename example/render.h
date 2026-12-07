// Spec: example. Behaviour changes go through it.
#pragma once

#include <ngen/error.h>
#include <ngen/renderer/render_list.h>
#include <ngen/rhi/device.h>
#include <ngen/rhi/handle.h>

#include <cstddef>
#include <expected>
#include <vector>

namespace example
{
    // The compiled shader, relative to the working directory; on Android, resolved in the APK's assets.
    inline constexpr const char *kTriangleShaderPath = "shaders/triangle.spv";

    // Reads the compiled shader. NotFound, naming the path, when it cannot be read (SDL's error appended).
    [[nodiscard]] std::expected<std::vector<std::byte>, ngen::Error> loadShader(const char *path);

    // The triangle's GPU resources. It destroys what it created on destruction, so it must be destroyed
    // before the device it was created with.
    class Triangle
    {
    public:
        explicit Triangle(ngen::rhi::Device &device);
        ~Triangle();
        Triangle(const Triangle &) = delete;
        Triangle &operator=(const Triangle &) = delete;

        // Creates the vertex buffer, shader and pipeline from the compiled shader's bytes. The pipeline declares
        // the renderer's frame group layout at BindingSlot::Frame.
        [[nodiscard]] std::expected<void, ngen::Error> create(const std::vector<std::byte> &shaderBytes,
                                                              const ngen::rhi::BindGroupLayout &frameGroupLayout);

        // Adds the triangle to the list as one draw item in the given stage.
        void draw(ngen::renderer::RenderList &list, ngen::renderer::StageId stage) const;

    private:
        ngen::rhi::Device &device_;
        ngen::rhi::BufferHandle vertexBuffer_;
        ngen::rhi::ShaderHandle shader_;
        ngen::rhi::PipelineHandle pipeline_;
    };

    // The sprites' GPU resources: two generated textures and the sampler they share. Like Triangle, it destroys
    // what it created on destruction, so it must be destroyed before the device it was created with.
    class Sprites
    {
    public:
        explicit Sprites(ngen::rhi::Device &device);
        ~Sprites();
        Sprites(const Sprites &) = delete;
        Sprites &operator=(const Sprites &) = delete;

        // Creates the checkerboard and stripes textures, fills them, and creates the sampler.
        [[nodiscard]] std::expected<void, ngen::Error> create();

        // Adds the three sprites to the list, in the given stage.
        void draw(ngen::renderer::RenderList &list, ngen::renderer::StageId stage) const;

    private:
        ngen::rhi::Device &device_;
        ngen::rhi::TextureHandle checkerboard_;
        ngen::rhi::TextureHandle stripes_;
        ngen::rhi::SamplerHandle sampler_;
    };
} // namespace example
