// Spec: example-mesh. Behaviour changes go through it.
#include "mesh.h"

#include "../support/die.h"
#include "../support/matrix.h"
#include "../support/parameters.h"
#include "../support/projection.h"

#include <mesh_material_layout.h>

#include <ngen/renderer/material_layout.h>
#include <ngen/rhi/descriptions.h>

#include <SDL3/SDL.h>

#include <array>
#include <cstddef>
#include <cstdint>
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

        auto die = createDieBuffers(device);
        if (!die)
        {
            return std::unexpected(std::move(die.error()));
        }
        die_ = *die;

        auto spots = createDieSpots(device);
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
        item.vertexBuffer = {die_.vertices};
        item.vertexLayout = ngen::renderer::VertexLayout::TwoUvSets;
        item.indexBuffer = {die_.indices, ngen::rhi::IndexType::Uint32};
        item.indexCount = kCubeIndexCount;
        item.world = multiply(rotationX(kTilt), rotationY(kTurnSpeed * seconds));
        item.lights.indices[0] = light;
        item.lights.count = 1;
        list.add(item);

        // The same die at the same moment from the side, in a list with its own camera and light pool.
        ngen::renderer::RenderToTextureAction &action = frame.addAction(view_, viewColor_, viewDepth_);
        action.list.setCamera(viewOpaque_, {sideView(), example::makeProjection(kViewSize)});
        action.list.setAmbient(ambient);
        item.stage = viewOpaque_;
        item.lights.indices[0] = action.list.addLight(sun);
        action.list.add(item);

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

    std::vector<SceneMaterial> Mesh::materials() const
    {
        std::vector<SceneMaterial> materials = sprites_.materials();
        if (!material_.isNull())
        {
            materials.push_back({material_, mesh_material_layout::kSource, mesh_material_layout::kLayout});
        }
        return materials;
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
        device_->destroy(die_.indices);
        device_->destroy(die_.vertices);
        material_ = {};
        spots_ = {};
        viewColor_ = {};
        viewDepth_ = {};
        sampler_ = {};
        die_ = {};
        device_ = nullptr;
        renderer_ = nullptr;
    }
} // namespace example
