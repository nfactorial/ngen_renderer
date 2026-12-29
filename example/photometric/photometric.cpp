// Spec: example-photometric. Behaviour changes go through it.
//
// Lighting a scene in real units: how the light values, the exposure and the tone mapper fit together.
//
// 1. Lights are given their real values, a world unit being one metre: a directional light in lux (the sun, 100,000),
//    a point light in candela (candelaOf turns a bulb's lumens into it), ambient light and a material's emission in
//    nits.
// 2. Real values are far apart, and many are larger than a 16-bit float holds, so each render list has an exposure,
//    set as a camera's EV100 (RenderList::setEv100). The renderer and the shading models scale every light and every
//    emission by it before they are written. A view's EV100 is the one a camera would use there: about 15 in sunlight,
//    about 5 in a dim room.
// 3. Each view is drawn into a high-dynamic-range texture, which holds its values already exposed.
// 4. The tone mapper turns those values into what a display shows. It takes no exposure of its own: the lists'
//    exposures have been applied, so one tone mapper serves both views.
#include "photometric.h"

#include "../support/die.h"
#include "../support/matrix.h"
#include "../support/parameters.h"
#include "../support/projection.h"
#include "../support/texture.h"

#include <ivory_material_layout.h>

#include <ngen/renderer/material_layout.h>
#include <ngen/rhi/descriptions.h>

#include <SDL3/SDL.h>

#include <utility>

namespace
{
    using ngen::platform::PixelSize;
    using ngen::renderer::Matrix4;
    using ngen::rhi::TextureFormat;

    constexpr const char *kViewListName = "View";
    constexpr uint32_t kViewSampleCount = 4;
    constexpr TextureFormat kHdrFormat = TextureFormat::R16G16B16A16Float;

    // Tunables.
    constexpr float kTurnSpeed = 0.6f; // rad/s about Y
    constexpr std::array<float, 3> kAlbedo = {0.7f, 0.66f, 0.58f};
    constexpr float kRoughness = 0.4f;
    constexpr std::array<float, 3> kSpotAlbedo = {0.03f, 0.03f, 0.03f};
    constexpr std::array<float, 3> kGlowColour = {1.0f, 0.35f, 0.05f};
    constexpr float kGlowLuminance = 20.0f;                     // nits
    constexpr float kSunIlluminance = 100000.0f;                // lux
    constexpr std::array<float, 3> kSunColour = {1.0f, 1.0f, 1.0f};
    constexpr std::array<float, 3> kSky = {3000, 4500, 6500};   // nits, the Sun's ambient
    constexpr float kSunEv100 = 15.0f;
    constexpr float kBulbLumens = 800.0f;
    constexpr std::array<float, 3> kBulbColour = {1.0f, 0.8f, 0.55f};
    constexpr std::array<float, 3> kBulbPosition = {0.8f, 1.0f, 1.3f}; // m
    constexpr std::array<float, 3> kRoomAmbient = {1.0f, 0.9f, 0.8f};  // nits
    constexpr float kRoomEv100 = 5.0f;

    constexpr std::array<float, 3> kSunDirection = {-0.4f, -1.0f, -0.6f};
    constexpr float kBulbRange = 10.0f; // m
    constexpr float kTilt = 0.5f;       // rad about X

    // The camera sits at (0, 0, 3) looking down -Z with +Y up.
    constexpr Matrix4 kView = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, -3, 1};

    // The bytes of the material's parameter block, checked against the layout ngen_compile_material wrote for it, as
    // are the block's texture and sampler, so changing the block in ivory_material.slang without this fails the build.
    struct IvoryParameters
    {
        std::array<float, 4> albedoRoughness; // rgb the die's albedo, a its roughness
        std::array<float, 4> spotAlbedo;      // rgb the spots' albedo, a 0
        std::array<float, 4> glow;            // rgb the glow's colour, a its luminance in nits
    };

    NGEN_CHECK_MATERIAL_SIZE(IvoryParameters, ivory_material_layout);
    NGEN_CHECK_MATERIAL_FIELD(IvoryParameters, albedoRoughness, ivory_material_layout);
    NGEN_CHECK_MATERIAL_FIELD(IvoryParameters, spotAlbedo, ivory_material_layout);
    NGEN_CHECK_MATERIAL_FIELD(IvoryParameters, glow, ivory_material_layout);
    NGEN_CHECK_MATERIAL_TEXTURE(0, spots, Texture2D, 1, ivory_material_layout);
    NGEN_CHECK_MATERIAL_RESOURCE(1, spotsSampler, Sampler, 1, ivory_material_layout);

    constexpr IvoryParameters kParameters = {{kAlbedo[0], kAlbedo[1], kAlbedo[2], kRoughness},
                                             {kSpotAlbedo[0], kSpotAlbedo[1], kSpotAlbedo[2], 0.0f},
                                             {kGlowColour[0], kGlowColour[1], kGlowColour[2], kGlowLuminance}};

    // The size of one view: half the width, rounded up, of the size the window's is taken as, by its height.
    PixelSize viewSize(const PixelSize window)
    {
        const PixelSize whole = example::textureSize(window);
        return {(whole.width + 1) / 2, whole.height};
    }
} // namespace

namespace example
{
    ngen::renderer::RendererConfiguration photometricConfiguration()
    {
        ngen::renderer::RendererConfiguration configuration;
        configuration.textureLists = {{kViewListName, {kHdrFormat, kViewSampleCount}, {{"Opaque", true}}, {0, 0, 0, 1}}};
        return configuration;
    }

    Photometric::Photometric(std::vector<std::byte> materialBytes) : materialBytes_(std::move(materialBytes))
    {
    }

    Photometric::~Photometric()
    {
        destroy();
    }

    std::expected<void, ngen::Error> Photometric::create(ngen::rhi::Device &device,
                                                         ngen::renderer::Renderer &renderer)
    {
        using namespace ngen::rhi;

        device_ = &device;
        renderer_ = &renderer;
        startNs_ = SDL_GetTicksNS();

        const auto view = renderer.stageList(kViewListName);
        if (!view)
        {
            return std::unexpected(
                ngen::makeError(ngen::ErrorCode::Internal, "the renderer has no View stage list"));
        }
        view_ = *view;

        const auto viewOpaque = renderer.stage("Opaque", view_);
        const auto postProcess = renderer.stage("PostProcess");
        if (!viewOpaque || !postProcess)
        {
            return std::unexpected(ngen::makeError(ngen::ErrorCode::Internal,
                                                   "the renderer lacks a stage the photometric example draws in"));
        }
        viewOpaque_ = *viewOpaque;
        postProcess_ = *postProcess;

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

        if (auto material = createMaterial(); !material)
        {
            return material;
        }

        auto toneMapper = ngen::renderer::ToneMapper::create(device);
        if (!toneMapper)
        {
            return std::unexpected(std::move(toneMapper.error()));
        }
        toneMapper_.emplace(std::move(*toneMapper));
        return {};
    }

    std::expected<void, ngen::Error> Photometric::createMaterial()
    {
        ngen::renderer::MaterialDescription description;
        description.spirv = materialBytes_;
        description.parameters = parameterBytes(kParameters);
        // The block's resources, in declaration order.
        description.resources = {{.elements = {spots_}}, {.elements = {sampler_}}};
        description.vertexLayout = ngen::renderer::VertexLayout::TwoUvSets;
        description.stageLists = {view_};
        auto material = renderer_->materials().create(description);
        if (!material)
        {
            return std::unexpected(std::move(material.error()));
        }
        material_ = *material;
        return {};
    }

    // Each handle is kept as soon as it is made, so destroySized releases what a failure leaves.
    std::expected<void, ngen::Error> Photometric::createSized(const PixelSize size)
    {
        ngen::rhi::TextureDescription description{size.width, size.height, kHdrFormat};
        description.renderTarget = true;
        description.sampleCount = kViewSampleCount;
        auto sun = device_->createTexture(description);
        if (!sun)
        {
            return std::unexpected(std::move(sun.error()));
        }
        sized_.sun = *sun;
        auto room = device_->createTexture(description);
        if (!room)
        {
            return std::unexpected(std::move(room.error()));
        }
        sized_.room = *room;
        description.format = TextureFormat::Depth;
        auto depth = device_->createTexture(description);
        if (!depth)
        {
            return std::unexpected(std::move(depth.error()));
        }
        sized_.depth = *depth;
        auto sunGroup = toneMapper_->createGroup(sized_.sun);
        if (!sunGroup)
        {
            return std::unexpected(std::move(sunGroup.error()));
        }
        sized_.sunGroup = *sunGroup;
        auto roomGroup = toneMapper_->createGroup(sized_.room);
        if (!roomGroup)
        {
            return std::unexpected(std::move(roomGroup.error()));
        }
        sized_.roomGroup = *roomGroup;
        sized_.size = size;
        return {};
    }

    void Photometric::destroySized() noexcept
    {
        device_->destroy(sized_.roomGroup);
        device_->destroy(sized_.sunGroup);
        device_->destroy(sized_.depth);
        device_->destroy(sized_.room);
        device_->destroy(sized_.sun);
        sized_ = {};
    }

    void Photometric::addView(SceneFrame &frame, const ngen::rhi::TextureHandle color,
                              const std::array<float, 3> &ambient, const float ev100,
                              const ngen::renderer::Light &light, const Matrix4 &world) const
    {
        ngen::renderer::RenderToTextureAction &action = frame.addAction(view_, color, sized_.depth);
        action.list.setCamera(viewOpaque_, {kView, makeProjection(sized_.size)});
        action.list.setAmbient(ambient);
        action.list.setEv100(ev100);

        ngen::renderer::MeshItem item;
        item.stage = viewOpaque_;
        item.material = material_;
        item.vertexBuffer = {die_.vertices};
        item.vertexLayout = ngen::renderer::VertexLayout::TwoUvSets;
        item.indexBuffer = {die_.indices, ngen::rhi::IndexType::Uint32};
        item.indexCount = kCubeIndexCount;
        item.world = world;
        item.lights.indices[0] = action.list.addLight(light);
        item.lights.count = 1;
        action.list.add(item);
    }

    std::expected<void, ngen::Error> Photometric::addToneMapped(SceneFrame &frame,
                                                                const ngen::rhi::BindGroupHandle group,
                                                                const std::array<float, 4> &area) const
    {
        auto item = toneMapper_->item(postProcess_, group, renderer_->frameConstants(), area);
        if (!item)
        {
            return std::unexpected(std::move(item.error()));
        }
        frame.list.add(*item);
        return {};
    }

    std::expected<void, ngen::Error> Photometric::draw(SceneFrame &frame, const PixelSize size)
    {
        if (const PixelSize wanted = viewSize(size); wanted != sized_.size)
        {
            destroySized();
            if (auto made = createSized(wanted); !made)
            {
                return made;
            }
        }

        const float seconds = static_cast<float>(SDL_GetTicksNS() - startNs_) * 1e-9f;
        const Matrix4 world = multiply(rotationX(kTilt), rotationY(kTurnSpeed * seconds));
        addView(frame, sized_.sun, kSky, kSunEv100,
                ngen::renderer::DirectionalLight{kSunDirection, kSunColour, kSunIlluminance}, world);
        addView(frame, sized_.room, kRoomAmbient, kRoomEv100,
                ngen::renderer::PointLight{kBulbPosition, kBulbColour, ngen::renderer::candelaOf(kBulbLumens),
                                           kBulbRange},
                world);

        if (auto added = addToneMapped(frame, sized_.sunGroup, {0, 0, 0.5f, 1}); !added)
        {
            return added;
        }
        return addToneMapped(frame, sized_.roomGroup, {0.5f, 0, 0.5f, 1});
    }

    std::vector<SceneMaterial> Photometric::materials() const
    {
        if (material_.isNull())
        {
            return {};
        }
        return {{material_, ivory_material_layout::kSource, ivory_material_layout::kLayout}};
    }

    void Photometric::destroy() noexcept
    {
        if (device_ == nullptr)
        {
            return;
        }
        // Destroying a null handle is ignored, so this also cleans up after a failed create or draw.
        destroySized();
        toneMapper_.reset();
        renderer_->materials().destroy(material_);
        device_->destroy(sampler_);
        device_->destroy(spots_);
        device_->destroy(die_.indices);
        device_->destroy(die_.vertices);
        material_ = {};
        sampler_ = {};
        spots_ = {};
        die_ = {};
        device_ = nullptr;
        renderer_ = nullptr;
    }
} // namespace example
