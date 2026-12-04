// Spec: example. Behaviour changes go through it.
#include "render.h"

#include <ngen/rhi/descriptions.h>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <fstream>
#include <span>
#include <string>
#include <utility>

namespace
{
    // Interleaved in binding 0: position at offset 0 (location 0), colour at offset 8 (location 1).
    struct Vertex
    {
        float position[2];
        float color[3];
    };

    static_assert(sizeof(Vertex) == 20);

    constexpr std::array<Vertex, 3> kVertices = {{
        {{0.0f, -0.5f}, {1.0f, 0.0f, 0.0f}},
        {{0.5f, 0.5f}, {0.0f, 1.0f, 0.0f}},
        {{-0.5f, 0.5f}, {0.0f, 0.0f, 1.0f}},
    }};

    constexpr uint32_t kTextureSize = 8;
    using Pixels = std::array<uint8_t, kTextureSize * kTextureSize * 4>;

    void setPixel(Pixels &pixels, const uint32_t x, const uint32_t y, const std::array<uint8_t, 4> &rgba)
    {
        std::ranges::copy(rgba, pixels.begin() + (y * kTextureSize + x) * 4);
    }

    // 1-pixel squares alternating white and grey (128, 128, 128).
    Pixels makeCheckerboard()
    {
        Pixels pixels{};
        for (uint32_t y = 0; y < kTextureSize; ++y)
        {
            for (uint32_t x = 0; x < kTextureSize; ++x)
            {
                const uint8_t value = (x + y) % 2 == 0 ? 255 : 128;
                setPixel(pixels, x, y, {value, value, value, 255});
            }
        }
        return pixels;
    }

    // 1-pixel columns alternating opaque red and transparent (alpha 0).
    Pixels makeStripes()
    {
        Pixels pixels{};
        for (uint32_t y = 0; y < kTextureSize; ++y)
        {
            for (uint32_t x = 0; x < kTextureSize; ++x)
            {
                setPixel(pixels, x, y, x % 2 == 0 ? std::array<uint8_t, 4>{255, 0, 0, 255} : std::array<uint8_t, 4>{});
            }
        }
        return pixels;
    }
} // namespace

namespace example
{
    std::expected<std::vector<std::byte>, ngen::Error> loadShader(const char *const path)
    {
        std::ifstream file(path, std::ios::ate | std::ios::binary);
        if (!file.is_open())
        {
            return std::unexpected(ngen::makeError(ngen::ErrorCode::NotFound,
                                                   std::string("could not open the shader \"") + path + "\""));
        }

        std::vector<std::byte> bytes(static_cast<size_t>(file.tellg()));
        file.seekg(0);
        file.read(reinterpret_cast<char *>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
        if (!file)
        {
            return std::unexpected(ngen::makeError(ngen::ErrorCode::Internal,
                                                   std::string("could not read the shader \"") + path + "\""));
        }
        return bytes;
    }

    Triangle::Triangle(ngen::rhi::Device &device) : device_(device)
    {
    }

    Triangle::~Triangle()
    {
        // Destroying a null handle is ignored, so this also cleans up after a failed create.
        device_.destroy(pipeline_);
        device_.destroy(shader_);
        device_.destroy(vertexBuffer_);
    }

    std::expected<void, ngen::Error> Triangle::create(const std::vector<std::byte> &shaderBytes,
                                                       const ngen::rhi::BindGroupLayout &frameGroupLayout)
    {
        using namespace ngen::rhi;

        auto buffer = device_.createBuffer({sizeof(kVertices), BufferUsage::Vertex});
        if (!buffer)
        {
            return std::unexpected(std::move(buffer.error()));
        }
        vertexBuffer_ = *buffer;

        if (auto written = device_.writeBuffer(vertexBuffer_, 0, std::as_bytes(std::span(kVertices))); !written)
        {
            return std::unexpected(std::move(written.error()));
        }

        auto shader = device_.createShader({shaderBytes});
        if (!shader)
        {
            return std::unexpected(std::move(shader.error()));
        }
        shader_ = *shader;

        GraphicsPipelineDescription description;
        description.vertex = {shader_, "vertexMain"};
        description.fragment = {shader_, "fragmentMain"};
        description.bindings = {{0, sizeof(Vertex)}};
        description.attributes = {
            {0, 0, Format::R32G32Float, offsetof(Vertex, position)},
            {1, 0, Format::R32G32B32Float, offsetof(Vertex, color)},
        };
        description.cull = CullMode::None;
        description.groups[static_cast<size_t>(BindingSlot::Frame)] = frameGroupLayout;

        auto pipeline = device_.createPipeline(description);
        if (!pipeline)
        {
            return std::unexpected(std::move(pipeline.error()));
        }
        pipeline_ = *pipeline;
        return {};
    }

    void Triangle::draw(ngen::renderer::RenderList &list, const ngen::renderer::StageId stage) const
    {
        ngen::renderer::DrawItem item;
        item.stage = stage;
        item.pipeline = pipeline_;
        item.vertexBuffers = {{0, vertexBuffer_}};
        item.vertexCount = static_cast<uint32_t>(kVertices.size());
        list.add(std::move(item));
    }

    Sprites::Sprites(ngen::rhi::Device &device) : device_(device)
    {
    }

    Sprites::~Sprites()
    {
        // Destroying a null handle is ignored, so this also cleans up after a failed create.
        device_.destroy(sampler_);
        device_.destroy(stripes_);
        device_.destroy(checkerboard_);
    }

    std::expected<void, ngen::Error> Sprites::create()
    {
        using namespace ngen::rhi;

        const auto makeTexture = [this](const Pixels &pixels) -> std::expected<TextureHandle, ngen::Error>
        {
            auto texture = device_.createTexture({kTextureSize, kTextureSize, TextureFormat::R8G8B8A8Unorm});
            if (!texture)
            {
                return texture;
            }
            if (auto written = device_.writeTexture(*texture, std::as_bytes(std::span(pixels))); !written)
            {
                device_.destroy(*texture);
                return std::unexpected(std::move(written.error()));
            }
            return texture;
        };

        auto checkerboard = makeTexture(makeCheckerboard());
        if (!checkerboard)
        {
            return std::unexpected(std::move(checkerboard.error()));
        }
        checkerboard_ = *checkerboard;

        auto stripes = makeTexture(makeStripes());
        if (!stripes)
        {
            return std::unexpected(std::move(stripes.error()));
        }
        stripes_ = *stripes;

        auto sampler = device_.createSampler(
            {Filter::Nearest, Filter::Nearest, AddressMode::Repeat, AddressMode::Repeat});
        if (!sampler)
        {
            return std::unexpected(std::move(sampler.error()));
        }
        sampler_ = *sampler;
        return {};
    }

    void Sprites::draw(ngen::renderer::RenderList &list, const ngen::renderer::StageId stage) const
    {
        ngen::renderer::Sprite sprite;
        sprite.stage = stage;
        sprite.sampler = sampler_;

        // S1: the stripes on layer 1, over the left checkerboard; the uv repeats the 8 x 8 texture twice across.
        sprite.layer = 1;
        sprite.texture = stripes_;
        sprite.position = {64, 64};
        sprite.size = {192, 192};
        sprite.uv = {0, 0, 2, 2};
        list.add(sprite);

        // S2 and S3: the checkerboard on layer 0, the right one half-transparent.
        sprite.layer = 0;
        sprite.texture = checkerboard_;
        sprite.position = {32, 32};
        sprite.size = {128, 128};
        sprite.uv = {0, 0, 1, 1};
        list.add(sprite);

        sprite.position = {480, 32};
        sprite.tint = {1, 1, 1, 0.5f};
        list.add(sprite);
    }
} // namespace example
