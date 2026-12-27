// Spec: example-mesh. Behaviour changes go through it.
#include "mesh.h"

#include "../support/geometry.h"
#include "../support/matrix.h"
#include "../support/parameters.h"
#include "../support/projection.h"
#include "../support/texture.h"

#include <mesh_material_layout.h>

#include <ngen/renderer/material_layout.h>
#include <ngen/rhi/descriptions.h>

#include <SDL3/SDL.h>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <utility>
#include <vector>

namespace
{
    using ngen::renderer::Matrix4;

    // The stage list the die's second view is drawn in, and the size and samples of the textures it is drawn to.
    constexpr const char *kViewListName = "Die view";
    constexpr ngen::platform::PixelSize kViewSize{256, 256};
    constexpr uint32_t kViewSampleCount = 4;

    // Tunables.
    constexpr float kTurnSpeed = 0.6f; // rad/s about Y
    constexpr float kTilt = 0.5f;      // rad about X
    constexpr float kLightIntensity = 3.0f;
    constexpr std::array<float, 4> kViewClearColor = {0.15f, 0.15f, 0.2f, 1.0f};

    // The bytes of the material's parameter block, checked against the layout ngen_compile_material wrote for it, as
    // are the block's texture and sampler, so changing the block in mesh_material.slang without this fails the build.
    struct MeshParameters
    {
        std::array<float, 4> albedoAlpha;   // rgb albedo, a alpha
        std::array<float, 4> surface;       // x roughness, y metalness, z index of refraction, w specular weight
        std::array<float, 4> specularColor; // rgb
        std::array<float, 4> emissive;      // rgb the spots' colour, a the emissive strength
    };

    NGEN_CHECK_MATERIAL_SIZE(MeshParameters, mesh_material_layout);
    NGEN_CHECK_MATERIAL_FIELD(MeshParameters, albedoAlpha, mesh_material_layout);
    NGEN_CHECK_MATERIAL_FIELD(MeshParameters, surface, mesh_material_layout);
    NGEN_CHECK_MATERIAL_FIELD(MeshParameters, specularColor, mesh_material_layout);
    NGEN_CHECK_MATERIAL_FIELD(MeshParameters, emissive, mesh_material_layout);
    NGEN_CHECK_MATERIAL_TEXTURE(0, spots, Texture2D, 1, mesh_material_layout);
    NGEN_CHECK_MATERIAL_RESOURCE(1, spotsSampler, Sampler, 1, mesh_material_layout);

    // Tunables: a dark blue die with a bluish highlight and warm spots.
    constexpr MeshParameters kParameters = {{0.06f, 0.08f, 0.2f, 1.0f},
                                            {0.4f, 0.0f, 2.4f, 1.0f},
                                            {0.4f, 0.8f, 1.0f, 0.0f},
                                            {0.25f, 0.2f, 0.1f, 4.0f}};

    // The spots' texture is a grid of cells, one for each number: 1 to 3 across the top row, 4 to 6 below.
    constexpr uint32_t kColumns = 3;
    constexpr uint32_t kRows = 2;
    constexpr uint32_t kCellSize = 64;
    constexpr uint32_t kSpotsWidth = kColumns * kCellSize;
    constexpr uint32_t kSpotsHeight = kRows * kCellSize;
    constexpr float kSpotRadius = 7.0f;

    // The number on the face with that outward normal. Opposite faces add up to 7.
    uint32_t faceNumber(const float (&normal)[3])
    {
        if (normal[0] != 0)
        {
            return normal[0] > 0 ? 1 : 6;
        }
        if (normal[1] != 0)
        {
            return normal[1] > 0 ? 2 : 5;
        }
        return normal[2] > 0 ? 3 : 4;
    }

    // The shared cube, each face's uv1 covering the cell of its number.
    std::array<example::TwoUvVertex, example::kCubeVertexCount> dieVertices()
    {
        const auto cube = example::cubeVertices();
        std::array<example::TwoUvVertex, example::kCubeVertexCount> vertices{};
        for (size_t i = 0; i < vertices.size(); ++i)
        {
            const uint32_t cell = faceNumber(cube[i].normal) - 1;
            vertices[i].shared = cube[i];
            vertices[i].uv1[0] = (static_cast<float>(cell % kColumns) + cube[i].uv0[0]) / kColumns;
            vertices[i].uv1[1] = (static_cast<float>(cell / kColumns) + cube[i].uv0[1]) / kRows;
        }
        return vertices;
    }

    // Where a spot's centre is in its cell, in texels.
    struct Spot
    {
        float x;
        float y;
    };

    // The spots of a number, laid out as on a die.
    std::vector<Spot> spotsOf(const uint32_t number)
    {
        constexpr float kNear = 16;
        constexpr float kMiddle = 32;
        constexpr float kFar = 48;
        std::vector<Spot> spots;
        if (number % 2 == 1)
        {
            spots.push_back({kMiddle, kMiddle});
        }
        if (number >= 2)
        {
            spots.insert(spots.end(), {{kNear, kNear}, {kFar, kFar}});
        }
        if (number >= 4)
        {
            spots.insert(spots.end(), {{kFar, kNear}, {kNear, kFar}});
        }
        if (number == 6)
        {
            spots.insert(spots.end(), {{kNear, kMiddle}, {kFar, kMiddle}});
        }
        return spots;
    }

    // Opaque white where a texel's centre is within a spot, else opaque black.
    std::vector<uint8_t> spotsPixels()
    {
        std::vector<uint8_t> pixels(size_t{kSpotsWidth} * kSpotsHeight * 4);
        for (uint32_t y = 0; y < kSpotsHeight; ++y)
        {
            for (uint32_t x = 0; x < kSpotsWidth; ++x)
            {
                const uint32_t number = y / kCellSize * kColumns + x / kCellSize + 1;
                const float centreX = static_cast<float>(x % kCellSize) + 0.5f;
                const float centreY = static_cast<float>(y % kCellSize) + 0.5f;
                const bool white = std::ranges::any_of(spotsOf(number), [&](const Spot &spot) {
                    const float dx = centreX - spot.x;
                    const float dy = centreY - spot.y;
                    return dx * dx + dy * dy <= kSpotRadius * kSpotRadius;
                });
                const uint8_t value = white ? 255 : 0;
                const size_t texel = (size_t{y} * kSpotsWidth + x) * 4;
                pixels[texel] = value;
                pixels[texel + 1] = value;
                pixels[texel + 2] = value;
                pixels[texel + 3] = 255;
            }
        }
        return pixels;
    }

    // The camera sits at (0, 0, 3) looking down -Z with +Y up.
    constexpr Matrix4 kView = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, -3, 1};

    // The second view's camera, 3 from the die's centre, looks down on it from one side.
    Matrix4 sideView()
    {
        return example::multiply(example::translation({0, 0, -3}),
                                 example::multiply(example::rotationX(0.6f), example::rotationY(-0.8f)));
    }
} // namespace

namespace example
{
    ngen::renderer::RendererConfiguration meshConfiguration()
    {
        ngen::renderer::RendererConfiguration configuration = opaqueDepthConfiguration();
        configuration.textureLists = {{kViewListName,
                                       {ngen::rhi::TextureFormat::R8G8B8A8Unorm, kViewSampleCount},
                                       {{"Opaque", true}},
                                       kViewClearColor}};
        return configuration;
    }

    Mesh::Mesh(std::vector<std::byte> materialBytes) : materialBytes_(std::move(materialBytes))
    {
    }

    Mesh::~Mesh()
    {
        destroy();
    }

    std::expected<void, ngen::Error> Mesh::create(ngen::rhi::Device &device, ngen::renderer::Renderer &renderer)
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

        const auto view = renderer.stageList(kViewListName);
        if (!view)
        {
            return std::unexpected(
                ngen::makeError(ngen::ErrorCode::Internal, "the renderer has no Die view stage list"));
        }
        view_ = *view;

        const auto viewOpaque = renderer.stage("Opaque", view_);
        if (!viewOpaque)
        {
            return std::unexpected(
                ngen::makeError(ngen::ErrorCode::Internal, "the renderer's Die view has no Opaque stage"));
        }
        viewOpaque_ = *viewOpaque;

        const auto vertices = dieVertices();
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

        const auto pixels = spotsPixels();
        auto spots = createFilledTexture(device, {kSpotsWidth, kSpotsHeight, TextureFormat::R8G8B8A8Unorm},
                                         std::as_bytes(std::span(pixels)));
        if (!spots)
        {
            return std::unexpected(std::move(spots.error()));
        }
        spots_ = *spots;

        auto sampler = device.createSampler(
            {Filter::Linear, Filter::Linear, AddressMode::ClampToEdge, AddressMode::ClampToEdge});
        if (!sampler)
        {
            return std::unexpected(std::move(sampler.error()));
        }
        sampler_ = *sampler;

        TextureDescription viewDescription{kViewSize.width, kViewSize.height, TextureFormat::R8G8B8A8Unorm};
        viewDescription.renderTarget = true;
        viewDescription.sampleCount = kViewSampleCount;
        auto viewColor = device.createTexture(viewDescription);
        if (!viewColor)
        {
            return std::unexpected(std::move(viewColor.error()));
        }
        viewColor_ = *viewColor;

        viewDescription.format = TextureFormat::Depth;
        auto viewDepth = device.createTexture(viewDescription);
        if (!viewDepth)
        {
            return std::unexpected(std::move(viewDepth.error()));
        }
        viewDepth_ = *viewDepth;

        ngen::renderer::MaterialDescription description;
        description.spirv = materialBytes_;
        description.parameters = parameterBytes(kParameters);
        // The block's resources, in declaration order.
        description.resources = {{.elements = {spots_}}, {.elements = {sampler_}}};
        description.vertexLayout = ngen::renderer::VertexLayout::TwoUvSets;
        description.stageLists = {ngen::renderer::StageListId{}, view_};
        auto material = renderer.materials().create(description);
        if (!material)
        {
            return std::unexpected(std::move(material.error()));
        }
        material_ = *material;

        if (auto sprites = sprites_.create(device, renderer); !sprites)
        {
            return sprites;
        }
        // The sprites draw in the UI stage, so it is there once they are created.
        ui_ = *renderer.stage("UI");
        return {};
    }

    std::expected<void, ngen::Error> Mesh::draw(SceneFrame &frame, const ngen::platform::PixelSize size)
    {
        auto &list = frame.list;
        list.setCamera(opaque_, {kView, example::makeProjection(size)});

        constexpr std::array<float, 3> ambient = {0.05f, 0.05f, 0.05f};
        const ngen::renderer::DirectionalLight sun{{-0.4f, -1.0f, -0.6f}, {1, 1, 1}, kLightIntensity};
        list.setAmbient(ambient);
        const uint32_t light = list.addLight(sun);

        const float seconds = static_cast<float>(SDL_GetTicksNS() - startNs_) * 1e-9f;
        ngen::renderer::MeshItem item;
        item.stage = opaque_;
        item.material = material_;
        item.vertexBuffers = {{0, vertexBuffer_}};
        item.vertexLayout = ngen::renderer::VertexLayout::TwoUvSets;
        item.indexBuffer = {indexBuffer_, ngen::rhi::IndexType::Uint32};
        item.indexCount = kCubeIndexCount;
        item.world = multiply(rotationX(kTilt), rotationY(kTurnSpeed * seconds));
        item.lights.indices[0] = light;
        item.lights.count = 1;
        list.add(item);

        // The same die at the same moment from the side, in a list with its own camera and light pool.
        ngen::renderer::RenderToTextureAction action{view_, viewColor_, viewDepth_, {}};
        action.list.setCamera(viewOpaque_, {sideView(), example::makeProjection(kViewSize)});
        action.list.setAmbient(ambient);
        item.stage = viewOpaque_;
        item.lights.indices[0] = action.list.addLight(sun);
        action.list.add(std::move(item));
        frame.actions.push_back(std::move(action));

        if (auto sprites = sprites_.draw(frame, size); !sprites)
        {
            return sprites;
        }

        // The view's sprite, on a layer over the sprites'.
        ngen::renderer::Sprite viewSprite;
        viewSprite.stage = ui_;
        viewSprite.layer = 2;
        viewSprite.texture = viewColor_;
        viewSprite.sampler = sampler_;
        viewSprite.position = {416, 256};
        viewSprite.size = {192, 192};
        list.add(viewSprite);
        return {};
    }

    void Mesh::destroy() noexcept
    {
        // The sprites were created last, so they go first.
        sprites_.destroy();
        if (device_ == nullptr)
        {
            return;
        }
        // Destroying a null handle is ignored, so this also cleans up after a failed create.
        renderer_->materials().destroy(material_);
        device_->destroy(spots_);
        device_->destroy(viewColor_);
        device_->destroy(viewDepth_);
        device_->destroy(sampler_);
        device_->destroy(indexBuffer_);
        device_->destroy(vertexBuffer_);
        material_ = {};
        spots_ = {};
        viewColor_ = {};
        viewDepth_ = {};
        sampler_ = {};
        indexBuffer_ = {};
        vertexBuffer_ = {};
        device_ = nullptr;
        renderer_ = nullptr;
    }
} // namespace example
