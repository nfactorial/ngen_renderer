// Spec: example-materials. Behaviour changes go through it.
#include "materials.h"

#include "../support/geometry.h"
#include "../support/matrix.h"
#include "../support/parameters.h"
#include "../support/projection.h"

#include <tile_material_layout.h>

#include <ngen/renderer/material_layout.h>
#include <ngen/rhi/descriptions.h>

#include <SDL3/SDL.h>

#include <span>
#include <string_view>
#include <utility>

namespace
{
    using ngen::renderer::MaterialBlend;
    using ngen::renderer::Matrix4;
    using ngen::rhi::CullMode;

    // Tunables.
    constexpr float kTurnSpeedZ = 0.1f; // rad/s, tiles 1 and 2
    constexpr float kTurnSpeedY = 0.8f; // rad/s, tiles 7 and 8
    constexpr float kTileRoughness = 0.3f;
    constexpr float kLightIntensity = 2.5f;

    constexpr float kTileScale = 1.1f;
    constexpr std::array<float, 4> kColumns = {-2.1f, -0.7f, 0.7f, 2.1f};
    constexpr std::array<float, 2> kRows = {0.75f, -0.75f};
    static_assert(kColumns.size() * kRows.size() == example::kTileCount);

    constexpr uint32_t kIndexCount = 6;

    // The bytes of the material's ParameterBlock, checked against the layout ngen_compile_material wrote for it.
    struct TileParameters
    {
        std::array<float, 4> albedoAlpha;        // rgb albedo, a alpha
        std::array<float, 4> roughnessMetalness; // x roughness, y metalness
        std::array<float, 4> pattern;            // x alpha rings, y checkerboard squares per side
    };

    NGEN_CHECK_MATERIAL_SIZE(TileParameters, tile_material_layout);
    NGEN_CHECK_MATERIAL_FIELD(TileParameters, albedoAlpha, tile_material_layout);
    NGEN_CHECK_MATERIAL_FIELD(TileParameters, roughnessMetalness, tile_material_layout);
    NGEN_CHECK_MATERIAL_FIELD(TileParameters, pattern, tile_material_layout);

    enum class Turn
    {
        None,
        AboutZ,
        AboutY,
    };

    struct Tile
    {
        MaterialBlend blend;
        std::array<float, 4> albedoAlpha;
        float rings = 0;
        Turn turn = Turn::None;
        bool alphaToCoverage = false;
        CullMode cull = CullMode::Back;
        // Drawn in the Transparent stage rather than Opaque.
        bool transparent = false;
    };

    constexpr std::array<float, 4> kGreen = {0.2f, 0.7f, 0.3f, 1.0f};
    constexpr std::array<float, 4> kBlue = {0.2f, 0.4f, 0.9f, 0.4f};
    constexpr std::array<float, 4> kGold = {0.9f, 0.6f, 0.1f, 1.0f};

    // Left to right, top row first.
    constexpr std::array<Tile, example::kTileCount> kTiles = {{
        {.blend = MaterialBlend::Masked, .albedoAlpha = kGreen, .rings = 6, .turn = Turn::AboutZ},
        {.blend = MaterialBlend::Masked,
         .albedoAlpha = kGreen,
         .rings = 6,
         .turn = Turn::AboutZ,
         .alphaToCoverage = true},
        {.blend = MaterialBlend::Opaque, .albedoAlpha = kBlue},
        {.blend = MaterialBlend::Premultiplied, .albedoAlpha = kBlue, .transparent = true},
        {.blend = MaterialBlend::Additive, .albedoAlpha = {0.5f, 0.2f, 0.1f, 1.0f}, .transparent = true},
        {.blend = MaterialBlend::Multiply, .albedoAlpha = {1.0f, 0.5f, 0.2f, 1.0f}, .transparent = true},
        {.blend = MaterialBlend::Opaque, .albedoAlpha = kGold, .turn = Turn::AboutY, .cull = CullMode::None},
        {.blend = MaterialBlend::Opaque, .albedoAlpha = kGold, .turn = Turn::AboutY},
    }};

    constexpr TileParameters kWallParameters = {{0.7f, 0.7f, 0.7f, 1.0f}, {1.0f, 0.0f, 0.0f, 0.0f}, {0, 18, 0, 0}};

    // The camera sits at (0, 0, 4) looking down -Z with +Y up.
    constexpr Matrix4 kView = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, -4, 1};

    // A unit quad in the XY plane facing +Z, at uv0 (0, 0), (1, 0), (1, 1), (0, 1), v running up, so both triangles are
    // counter-clockwise seen from +Z.
    constexpr std::array<example::Vertex, 4> kQuad = {{
        {{-0.5f, -0.5f, 0}, {0, 0, 1}, {1, 0, 0, 1}, {0, 0}},
        {{0.5f, -0.5f, 0}, {0, 0, 1}, {1, 0, 0, 1}, {1, 0}},
        {{0.5f, 0.5f, 0}, {0, 0, 1}, {1, 0, 0, 1}, {1, 1}},
        {{-0.5f, 0.5f, 0}, {0, 0, 1}, {1, 0, 0, 1}, {0, 1}},
    }};
    constexpr std::array<uint16_t, kIndexCount> kIndices = {0, 1, 2, 0, 2, 3};

    std::expected<ngen::renderer::MaterialHandle, ngen::Error> createMaterial(
        ngen::renderer::MaterialStore &store, ngen::renderer::MaterialDescription description,
        const TileParameters &parameters)
    {
        description.parameters = example::parameterBytes(parameters);
        return store.create(description);
    }
} // namespace

namespace example
{
    RunOptions materialsRunOptions(const int argc, const char *const *const argv)
    {
        RunOptions options;
        for (auto &stage : options.renderer.stages)
        {
            if (stage.name == "Opaque" || stage.name == "Transparent")
            {
                stage.depth = true;
            }
        }
        options.sampleCount = 4;
        options.pipelineCacheFile = "materials_pipelines.bin";
        options.verbose = argc == 2 && std::string_view(argv[1]) == "--verbose";
        return options;
    }

    Matrix4 tileWorld(const size_t tile, const float seconds)
    {
        const Matrix4 place = translation({kColumns[tile % kColumns.size()], kRows[tile / kColumns.size()], 0});
        Matrix4 turn = scaling({1, 1, 1});
        switch (kTiles[tile].turn)
        {
        case Turn::None:
            break;
        case Turn::AboutZ:
            turn = rotationZ(kTurnSpeedZ * seconds);
            break;
        case Turn::AboutY:
            turn = rotationY(kTurnSpeedY * seconds);
            break;
        }
        return multiply(place, multiply(turn, scaling({kTileScale, kTileScale, kTileScale})));
    }

    Materials::Materials(std::vector<std::byte> materialBytes) : materialBytes_(std::move(materialBytes))
    {
    }

    Materials::~Materials()
    {
        destroy();
    }

    std::expected<void, ngen::Error> Materials::create(ngen::rhi::Device &device, ngen::renderer::Renderer &renderer)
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
        const auto transparent = renderer.stage("Transparent");
        if (!transparent)
        {
            return std::unexpected(ngen::makeError(ngen::ErrorCode::Internal, "the renderer has no Transparent stage"));
        }
        transparent_ = *transparent;

        auto vertexBuffer = createFilledBuffer(device, BufferUsage::Vertex, std::as_bytes(std::span(kQuad)));
        if (!vertexBuffer)
        {
            return std::unexpected(std::move(vertexBuffer.error()));
        }
        vertexBuffer_ = *vertexBuffer;
        auto indexBuffer = createFilledBuffer(device, BufferUsage::Index, std::as_bytes(std::span(kIndices)));
        if (!indexBuffer)
        {
            return std::unexpected(std::move(indexBuffer.error()));
        }
        indexBuffer_ = *indexBuffer;

        ngen::renderer::MaterialDescription description;
        description.spirv = materialBytes_;
        auto wall = createMaterial(renderer.materials(), description, kWallParameters);
        if (!wall)
        {
            return std::unexpected(std::move(wall.error()));
        }
        wall_ = *wall;

        for (size_t i = 0; i < kTiles.size(); ++i)
        {
            const Tile &tile = kTiles[i];
            description.blend = tile.blend;
            description.alphaToCoverage = tile.alphaToCoverage;
            description.cull = tile.cull;
            auto material = createMaterial(renderer.materials(), description,
                                           {tile.albedoAlpha, {kTileRoughness, 0, 0, 0}, {tile.rings, 0, 0, 0}});
            if (!material)
            {
                return std::unexpected(std::move(material.error()));
            }
            tiles_[i] = *material;
        }
        return {};
    }

    std::expected<void, ngen::Error> Materials::draw(SceneFrame &frame, const ngen::platform::PixelSize size)
    {
        auto &list = frame.list;
        const ngen::renderer::Camera camera{kView, makeProjection(size)};
        list.setCamera(opaque_, camera);
        list.setCamera(transparent_, camera);

        list.setAmbient({0.3f, 0.3f, 0.3f});
        const uint32_t light =
            list.addLight(ngen::renderer::DirectionalLight{{-0.3f, -0.5f, -1.0f}, {1, 1, 1}, kLightIntensity});

        const auto add = [&](const ngen::renderer::StageId stage, const ngen::renderer::MaterialHandle material,
                             const Matrix4 &world)
        {
            ngen::renderer::MeshItem item;
            item.stage = stage;
            item.material = material;
            item.vertexBuffer = {vertexBuffer_};
            item.indexBuffer = {indexBuffer_, ngen::rhi::IndexType::Uint16};
            item.indexCount = kIndexCount;
            item.world = world;
            item.lights.indices[0] = light;
            item.lights.count = 1;
            list.add(item);
        };

        add(opaque_, wall_, multiply(translation({0, 0, -0.5f}), scaling({7.2f, 5.4f, 1})));
        const float seconds = static_cast<float>(SDL_GetTicksNS() - startNs_) * 1e-9f;
        for (size_t i = 0; i < kTiles.size(); ++i)
        {
            add(kTiles[i].transparent ? transparent_ : opaque_, tiles_[i], tileWorld(i, seconds));
        }
        return {};
    }

    std::vector<SceneMaterial> Materials::materials() const
    {
        // Each has a shader of its own, though all are made from one source.
        std::vector<SceneMaterial> materials;
        const auto add = [&materials](const ngen::renderer::MaterialHandle material)
        {
            if (!material.isNull())
            {
                materials.push_back({material, tile_material_layout::kSource, tile_material_layout::kLayout});
            }
        };
        add(wall_);
        for (const auto material : tiles_)
        {
            add(material);
        }
        return materials;
    }

    void Materials::destroy() noexcept
    {
        if (device_ == nullptr)
        {
            return;
        }
        // Destroying a null handle is ignored, so this also cleans up after a failed create.
        for (auto &material : tiles_)
        {
            renderer_->materials().destroy(material);
            material = {};
        }
        renderer_->materials().destroy(wall_);
        device_->destroy(indexBuffer_);
        device_->destroy(vertexBuffer_);
        wall_ = {};
        indexBuffer_ = {};
        vertexBuffer_ = {};
        device_ = nullptr;
        renderer_ = nullptr;
    }
} // namespace example
