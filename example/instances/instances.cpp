// Spec: example-instances. Behaviour changes go through it.
#include "instances.h"

#include "../support/geometry.h"
#include "../support/matrix.h"
#include "../support/parameters.h"
#include "../support/projection.h"
#include "../support/texture.h"

#include <cube_material_layout.h>

#include <ngen/renderer/material_layout.h>
#include <ngen/rhi/descriptions.h>

#include <SDL3/SDL.h>

#include <cmath>
#include <numbers>
#include <span>
#include <utility>

namespace
{
    using ngen::renderer::MaterialResource;
    using ngen::renderer::Matrix4;

    // Tunables.
    constexpr float kTurnSpeed = 0.6f; // rad/s about Y
    constexpr float kCubeScale = 0.6f;
    constexpr float kSpacing = 1.0f;
    constexpr float kLightIntensity = 3.0f;

    constexpr float kTilt = 0.5f;       // rad about X
    constexpr float kPhaseStep = 0.2f;  // rad about Y between one cube and the next

    constexpr uint32_t kPatternSize = 8;
    constexpr uint8_t kWhite = 255;
    constexpr uint8_t kDark = 64;

    // The bytes of the material's parameter block, checked against the layout ngen_compile_material wrote for it, as
    // are the block's texture and sampler.
    struct CubeParameters
    {
        std::array<float, 4> albedo;             // rgb
        std::array<float, 4> roughnessMetalness; // x roughness, y metalness
    };

    NGEN_CHECK_MATERIAL_SIZE(CubeParameters, cube_material_layout);
    NGEN_CHECK_MATERIAL_FIELD(CubeParameters, albedo, cube_material_layout);
    NGEN_CHECK_MATERIAL_FIELD(CubeParameters, roughnessMetalness, cube_material_layout);
    NGEN_CHECK_MATERIAL_TEXTURE(0, pattern, Texture2D, 1, cube_material_layout);
    NGEN_CHECK_MATERIAL_RESOURCE(1, patternSampler, Sampler, 1, cube_material_layout);

    // The camera sits at (0, 0, 8.5) looking down -Z with +Y up.
    constexpr Matrix4 kView = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, -8.5f, 1};

    std::vector<std::byte> cubeParameters(const size_t column, const size_t row)
    {
        CubeParameters parameters{{0, 0, 0, 1}, {0.1f + 0.1f * static_cast<float>(row), 0, 0, 0}};
        for (size_t k = 0; k < 3; ++k)
        {
            const float turns = static_cast<float>(column) / example::kInstanceColumns - static_cast<float>(k) / 3.0f;
            parameters.albedo[k] = 0.5f + 0.4f * std::cos(2.0f * std::numbers::pi_v<float> * turns);
        }
        return example::parameterBytes(parameters);
    }

    // Whether texel (x, y) of pattern `pattern` is white rather than dark grey: all white, a checkerboard of 1-texel
    // squares, vertical stripes 2 texels wide, or white inside a dark border 1 texel wide.
    bool isWhite(const size_t pattern, const uint32_t x, const uint32_t y)
    {
        switch (pattern)
        {
        case 1:
            return (x + y) % 2 == 0;
        case 2:
            return x / 2 % 2 == 0;
        case 3:
            return x > 0 && x < kPatternSize - 1 && y > 0 && y < kPatternSize - 1;
        default:
            return true;
        }
    }

    std::array<uint8_t, kPatternSize * kPatternSize * 4> patternPixels(const size_t pattern)
    {
        std::array<uint8_t, kPatternSize * kPatternSize * 4> pixels{};
        for (uint32_t y = 0; y < kPatternSize; ++y)
        {
            for (uint32_t x = 0; x < kPatternSize; ++x)
            {
                const uint8_t value = isWhite(pattern, x, y) ? kWhite : kDark;
                const size_t texel = (y * kPatternSize + x) * 4;
                pixels[texel] = value;
                pixels[texel + 1] = value;
                pixels[texel + 2] = value;
                pixels[texel + 3] = 255;
            }
        }
        return pixels;
    }

    // The block's resources, in declaration order.
    std::vector<MaterialResource> cubeResources(const ngen::rhi::TextureHandle pattern,
                                                const ngen::rhi::SamplerHandle sampler)
    {
        return {{.elements = {pattern}}, {.elements = {sampler}}};
    }
} // namespace

namespace example
{
    RunOptions instancesRunOptions()
    {
        return {.renderer = opaqueDepthConfiguration(), .sampleCount = 4};
    }

    Matrix4 instanceWorld(const size_t cube, const float seconds)
    {
        const size_t column = cube % kInstanceColumns;
        const size_t row = cube / kInstanceColumns;
        const Matrix4 place = translation({(static_cast<float>(column) - 5.5f) * kSpacing,
                                           (3.5f - static_cast<float>(row)) * kSpacing, 0});
        const float angle = kTurnSpeed * seconds + kPhaseStep * static_cast<float>(cube);
        return multiply(place, multiply(rotationX(kTilt),
                                        multiply(rotationY(angle), scaling({kCubeScale, kCubeScale, kCubeScale}))));
    }

    Instances::Instances(std::vector<std::byte> materialBytes) : materialBytes_(std::move(materialBytes))
    {
    }

    Instances::~Instances()
    {
        destroy();
    }

    std::expected<void, ngen::Error> Instances::create(ngen::rhi::Device &device, ngen::renderer::Renderer &renderer)
    {
        using namespace ngen::rhi;

        device_ = &device;
        renderer_ = &renderer;
        startNs_ = SDL_GetTicksNS();

        const auto opaque = renderer.stage("Opaque");
        if (!opaque)
        {
            return std::unexpected(ngen::makeError(ngen::ErrorCode::Internal, "the renderer has no Opaque stage"));
        }
        opaque_ = *opaque;

        const auto vertices = cubeVertices();
        auto vertexBuffer = createFilledBuffer(device, BufferUsage::Vertex, std::as_bytes(std::span(vertices)));
        if (!vertexBuffer)
        {
            return std::unexpected(std::move(vertexBuffer.error()));
        }
        vertexBuffer_ = *vertexBuffer;

        const auto indices = cubeIndices();
        auto indexBuffer = createFilledBuffer(device, BufferUsage::Index, std::as_bytes(std::span(indices)));
        if (!indexBuffer)
        {
            return std::unexpected(std::move(indexBuffer.error()));
        }
        indexBuffer_ = *indexBuffer;

        for (size_t i = 0; i < patterns_.size(); ++i)
        {
            const auto pixels = patternPixels(i);
            auto texture = createFilledTexture(device, {kPatternSize, kPatternSize, TextureFormat::R8G8B8A8Unorm},
                                               std::as_bytes(std::span(pixels)));
            if (!texture)
            {
                return std::unexpected(std::move(texture.error()));
            }
            patterns_[i] = *texture;
        }

        auto sampler = device.createSampler(
            {Filter::Nearest, Filter::Nearest, AddressMode::Repeat, AddressMode::Repeat});
        if (!sampler)
        {
            return std::unexpected(std::move(sampler.error()));
        }
        sampler_ = *sampler;

        // The material the cubes are instances of has the first cube's values. It is destroyed once they are made,
        // whether or not that succeeded: the instances keep what they share with it.
        ngen::renderer::MaterialDescription description;
        description.spirv = materialBytes_;
        description.parameters = cubeParameters(0, 0);
        description.resources = cubeResources(patterns_[0], sampler_);
        auto base = renderer.materials().create(description);
        if (!base)
        {
            return std::unexpected(std::move(base.error()));
        }
        auto made = createCubes(*base);
        renderer.materials().destroy(*base);
        return made;
    }

    std::expected<void, ngen::Error> Instances::createCubes(const ngen::renderer::MaterialHandle base)
    {
        for (size_t i = 0; i < cubes_.size(); ++i)
        {
            const size_t column = i % kInstanceColumns;
            const size_t row = i / kInstanceColumns;
            auto cube = renderer_->materials().createInstance(
                base, {cubeParameters(column, row), cubeResources(patterns_[(column + row) % kPatternCount], sampler_)});
            if (!cube)
            {
                return std::unexpected(std::move(cube.error()));
            }
            cubes_[i] = *cube;
        }
        return {};
    }

    std::expected<void, ngen::Error> Instances::draw(SceneFrame &frame, const ngen::platform::PixelSize size)
    {
        auto &list = frame.list;
        list.setCamera(opaque_, {kView, makeProjection(size)});

        list.setAmbient({0.1f, 0.1f, 0.1f});
        const uint32_t light =
            list.addLight(ngen::renderer::DirectionalLight{{-0.4f, -1.0f, -0.6f}, {1, 1, 1}, kLightIntensity});

        const float seconds = static_cast<float>(SDL_GetTicksNS() - startNs_) * 1e-9f;
        for (size_t i = 0; i < cubes_.size(); ++i)
        {
            ngen::renderer::MeshItem item;
            item.stage = opaque_;
            item.material = cubes_[i];
            item.vertexBuffers = {{0, vertexBuffer_}};
            item.indexBuffer = {indexBuffer_, ngen::rhi::IndexType::Uint32};
            item.indexCount = kCubeIndexCount;
            item.world = instanceWorld(i, seconds);
            item.lights.indices[0] = light;
            item.lights.count = 1;
            list.add(std::move(item));
        }
        return {};
    }

    void Instances::destroy() noexcept
    {
        if (device_ == nullptr)
        {
            return;
        }
        // Destroying a null handle is ignored, so this also cleans up after a failed create.
        for (auto &cube : cubes_)
        {
            renderer_->materials().destroy(cube);
            cube = {};
        }
        device_->destroy(sampler_);
        sampler_ = {};
        for (auto &pattern : patterns_)
        {
            device_->destroy(pattern);
            pattern = {};
        }
        device_->destroy(indexBuffer_);
        device_->destroy(vertexBuffer_);
        indexBuffer_ = {};
        vertexBuffer_ = {};
        device_ = nullptr;
        renderer_ = nullptr;
    }
} // namespace example
