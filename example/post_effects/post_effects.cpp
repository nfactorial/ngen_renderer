// Spec: example-post-effects. Behaviour changes go through it.
//
// How a frame goes from the scene to the window. The bloom and tone mapping are this example's own code, made of what
// the renderer gives every game: texture stage lists, render-to-texture actions, and draw items with pipelines, bind
// groups and push constants of the game's.
//
// 1. The textures follow the window: "Scene" (W x H, R16G16B16A16Float, 4 samples) with its depth, and Bloom A and B
//    (half that size, 1 sample). draw() remakes them, and the bind groups that name them, when the size changes.
// 2. Action 0 draws the lit cubes into Scene, in the "Scene" stage list. The target holds values brighter than the
//    display can show.
// 3. Action 1, the bright pass, samples Scene (its resolved colour) and keeps what is above a threshold, into Bloom A.
// 4. Actions 2 and 3 blur it across, from Bloom A into Bloom B, then down, from B back into A. An action never samples
//    the texture it draws to.
// 5. The main list's PostProcess stage draws to the window: Scene plus Bloom A, exposed, compressed to the display's
//    range and sRGB encoded.
// 6. The main list's UI stage draws the sprites over that, so they are not bloomed or tone mapped.
//
// Each effect is a draw item of 3 vertices with no vertex buffer, which the vertex shader in post_effects.slang makes
// into one triangle covering its target. The renderer records the actions in order before the main list, and makes each
// action's texture readable to the passes after it.
#include "post_effects.h"

#include "../support/geometry.h"
#include "../support/matrix.h"
#include "../support/parameters.h"
#include "../support/projection.h"

#include <glow_material_layout.h>

#include <ngen/renderer/material_layout.h>

#include <SDL3/SDL.h>

#include <algorithm>
#include <utility>

namespace
{
    using ngen::platform::PixelSize;
    using ngen::renderer::Matrix4;
    using ngen::rhi::TextureFormat;

    constexpr const char *kSceneListName = "Scene";
    constexpr const char *kEffectListName = "Effect";
    constexpr uint32_t kSceneSampleCount = 4;
    constexpr TextureFormat kHdrFormat = TextureFormat::R16G16B16A16Float;

    // Tunables.
    constexpr float kTurnSpeed = 0.6f;      // rad/s about Y
    constexpr float kLightIntensity = 3.0f;
    constexpr float kGlowStrength = 6.0f;
    constexpr float kBrightThreshold = 1.0f;
    constexpr float kBlurRadius = 1.5f;     // texels of the bloom textures
    constexpr float kBloomStrength = 0.6f;
    constexpr float kExposure = 1.0f;

    constexpr float kCubeScale = 0.6f;
    constexpr float kSpacing = 1.1f;
    constexpr float kTilt = 0.5f;      // rad about X
    constexpr float kPhaseStep = 0.4f; // rad about Y between one cube and the next

    // The camera sits at (0, 0, 5) looking down -Z with +Y up.
    constexpr Matrix4 kView = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, -5, 1};

    // The bytes of the material's parameter block, checked against the layout ngen_compile_material wrote for it.
    struct GlowParameters
    {
        std::array<float, 4> albedo;             // rgb, a 1
        std::array<float, 4> roughnessMetalness; // x roughness, y metalness
        std::array<float, 4> emissive;           // rgb the glow's colour, a its strength
    };

    NGEN_CHECK_MATERIAL_SIZE(GlowParameters, glow_material_layout);
    NGEN_CHECK_MATERIAL_FIELD(GlowParameters, albedo, glow_material_layout);
    NGEN_CHECK_MATERIAL_FIELD(GlowParameters, roughnessMetalness, glow_material_layout);
    NGEN_CHECK_MATERIAL_FIELD(GlowParameters, emissive, glow_material_layout);

    constexpr GlowParameters kGrey = {{0.5f, 0.5f, 0.5f, 1}, {0.4f, 0, 0, 0}, {0, 0, 0, 0}};

    constexpr GlowParameters glowing(const std::array<float, 3> &colour)
    {
        return {{0.05f, 0.05f, 0.05f, 1}, {0.6f, 0, 0, 0}, {colour[0], colour[1], colour[2], kGlowStrength}};
    }

    // Each cube's values, from the left: grey ones, and between them an orange and a blue glowing one.
    constexpr std::array<GlowParameters, example::kGlowCubeCount> kCubes = {
        kGrey, glowing({1.0f, 0.35f, 0.05f}), kGrey, glowing({0.1f, 0.4f, 1.0f}), kGrey};

    // The size the window's is taken as: each side at least 1 and at most what a texture can be.
    PixelSize textureSize(const PixelSize window)
    {
        return {std::clamp(window.width, 1u, ngen::rhi::kMaxTextureSize),
                std::clamp(window.height, 1u, ngen::rhi::kMaxTextureSize)};
    }

    // Each side halved, rounded up.
    PixelSize halfSize(const PixelSize size)
    {
        return {(size.width + 1) / 2, (size.height + 1) / 2};
    }

    // A full-screen draw with an effect's pipeline and group, `values` being its push constants, kept in `constants`.
    std::expected<ngen::renderer::DrawItem, ngen::Error> effectItem(
        ngen::renderer::FrameConstants &constants, const ngen::renderer::StageId stage,
        const ngen::rhi::PipelineHandle pipeline, const ngen::rhi::BindGroupHandle group,
        const std::array<float, 4> &values)
    {
        const auto pushed = constants.add(std::as_bytes(std::span(values)));
        if (!pushed)
        {
            return std::unexpected(pushed.error());
        }
        ngen::renderer::DrawItem item;
        item.stage = stage;
        item.pipeline = pipeline;
        item.vertexCount = 3;
        item.group = group;
        item.pushConstants = *pushed;
        return item;
    }

    // The effects' Material layout: a sampler at binding 0, then `textures` textures.
    ngen::rhi::BindGroupLayout effectGroupLayout(const uint32_t textures)
    {
        ngen::rhi::BindGroupLayout layout{{{0, ngen::rhi::BindingKind::Sampler}}};
        for (uint32_t i = 0; i < textures; ++i)
        {
            layout.bindings.push_back({i + 1, ngen::rhi::BindingKind::SampledTexture});
        }
        return layout;
    }
} // namespace

namespace example
{
    ngen::renderer::RendererConfiguration postEffectsConfiguration()
    {
        ngen::renderer::RendererConfiguration configuration;
        configuration.textureLists = {
            {kSceneListName, {kHdrFormat, kSceneSampleCount}, {{"Opaque", true}}, {0.01f, 0.01f, 0.02f, 1.0f}},
            {kEffectListName, {kHdrFormat, 1}, {{"Effect"}}}};
        return configuration;
    }

    ngen::rhi::GraphicsPipelineDescription effectPipelineDescription(const ngen::rhi::ShaderHandle shader,
                                                                     const char *const fragmentEntry,
                                                                     const uint32_t textures,
                                                                     const ngen::rhi::PipelineTarget target)
    {
        using ngen::rhi::BindingSlot;

        ngen::rhi::GraphicsPipelineDescription description;
        description.vertex = {shader, "vertexMain"};
        description.fragment = {shader, fragmentEntry};
        description.cull = ngen::rhi::CullMode::None;
        description.groups[static_cast<uint32_t>(BindingSlot::Frame)] = ngen::renderer::Renderer::frameGroupLayout();
        description.groups[static_cast<uint32_t>(BindingSlot::Material)] = effectGroupLayout(textures);
        description.pushConstantSize = sizeof(std::array<float, 4>);
        description.targets = {target};
        return description;
    }

    PostEffects::PostEffects(std::vector<std::byte> materialBytes, std::vector<std::byte> effectBytes)
        : materialBytes_(std::move(materialBytes)), effectBytes_(std::move(effectBytes))
    {
    }

    PostEffects::~PostEffects()
    {
        destroy();
    }

    std::expected<void, ngen::Error> PostEffects::create(ngen::rhi::Device &device, ngen::renderer::Renderer &renderer)
    {
        device_ = &device;
        renderer_ = &renderer;
        startNs_ = SDL_GetTicksNS();

        const auto sceneList = renderer.stageList(kSceneListName);
        const auto effectList = renderer.stageList(kEffectListName);
        if (!sceneList || !effectList)
        {
            return std::unexpected(ngen::makeError(ngen::ErrorCode::Internal,
                                                   "the renderer lacks the Scene or the Effect stage list"));
        }
        sceneList_ = *sceneList;
        effectList_ = *effectList;

        const auto sceneStage = renderer.stage("Opaque", sceneList_);
        const auto effectStage = renderer.stage("Effect", effectList_);
        const auto postProcess = renderer.stage("PostProcess");
        if (!sceneStage || !effectStage || !postProcess)
        {
            return std::unexpected(ngen::makeError(ngen::ErrorCode::Internal,
                                                   "the renderer lacks a stage the post effects draw in"));
        }
        sceneStage_ = *sceneStage;
        effectStage_ = *effectStage;
        postProcess_ = *postProcess;

        auto cube = createCubeBuffers(device);
        if (!cube)
        {
            return std::unexpected(std::move(cube.error()));
        }
        cube_ = *cube;

        if (auto effects = createEffects(); !effects)
        {
            return effects;
        }
        if (auto materials = createMaterials(); !materials)
        {
            return materials;
        }
        return sprites_.create(device, renderer);
    }

    std::expected<void, ngen::Error> PostEffects::createEffects()
    {
        using namespace ngen::rhi;

        auto shader = device_->createShader({effectBytes_});
        if (!shader)
        {
            return std::unexpected(std::move(shader.error()));
        }
        shader_ = *shader;

        const TextureTarget bloom{kHdrFormat, 1};
        auto bright = device_->createPipeline(effectPipelineDescription(shader_, "brightMain", 1, bloom));
        if (!bright)
        {
            return std::unexpected(std::move(bright.error()));
        }
        brightPipeline_ = *bright;

        auto blur = device_->createPipeline(effectPipelineDescription(shader_, "blurMain", 1, bloom));
        if (!blur)
        {
            return std::unexpected(std::move(blur.error()));
        }
        blurPipeline_ = *blur;

        auto toneMap =
            device_->createPipeline(effectPipelineDescription(shader_, "toneMapMain", 2, SwapChainTarget{}));
        if (!toneMap)
        {
            return std::unexpected(std::move(toneMap.error()));
        }
        toneMapPipeline_ = *toneMap;

        auto sampler = device_->createSampler(
            {Filter::Linear, Filter::Linear, AddressMode::ClampToEdge, AddressMode::ClampToEdge});
        if (!sampler)
        {
            return std::unexpected(std::move(sampler.error()));
        }
        sampler_ = *sampler;
        return {};
    }

    std::expected<void, ngen::Error> PostEffects::createMaterials()
    {
        ngen::renderer::MaterialDescription description;
        description.spirv = materialBytes_;
        description.parameters = parameterBytes(kCubes[0]);
        description.stageLists = {sceneList_};
        auto base = renderer_->materials().create(description);
        if (!base)
        {
            return std::unexpected(std::move(base.error()));
        }
        cubes_[0] = *base;

        for (size_t i = 1; i < cubes_.size(); ++i)
        {
            auto cube = renderer_->materials().createInstance(cubes_[0], {parameterBytes(kCubes[i]), {}});
            if (!cube)
            {
                return std::unexpected(std::move(cube.error()));
            }
            cubes_[i] = *cube;
        }
        return {};
    }

    std::expected<ngen::rhi::TextureHandle, ngen::Error> PostEffects::createTarget(const PixelSize size,
                                                                                   const TextureFormat format,
                                                                                   const uint32_t sampleCount)
    {
        ngen::rhi::TextureDescription description{size.width, size.height, format};
        description.renderTarget = true;
        description.sampleCount = sampleCount;
        return device_->createTexture(description);
    }

    std::expected<ngen::rhi::BindGroupHandle, ngen::Error> PostEffects::createGroup(
        const std::span<const ngen::rhi::TextureHandle> textures)
    {
        ngen::rhi::BindGroupDescription description{effectGroupLayout(static_cast<uint32_t>(textures.size())),
                                                    {{0, sampler_}}};
        for (uint32_t i = 0; i < textures.size(); ++i)
        {
            description.entries.push_back({i + 1, textures[i]});
        }
        return device_->createBindGroup(description);
    }

    // Each handle is kept as soon as it is made, so destroySized releases what a failure leaves.
    std::expected<void, ngen::Error> PostEffects::createSized(const PixelSize size)
    {
        const PixelSize half = halfSize(size);
        auto scene = createTarget(size, kHdrFormat, kSceneSampleCount);
        if (!scene)
        {
            return std::unexpected(std::move(scene.error()));
        }
        sized_.scene = *scene;
        auto sceneDepth = createTarget(size, TextureFormat::Depth, kSceneSampleCount);
        if (!sceneDepth)
        {
            return std::unexpected(std::move(sceneDepth.error()));
        }
        sized_.sceneDepth = *sceneDepth;
        auto bloomA = createTarget(half, kHdrFormat, 1);
        if (!bloomA)
        {
            return std::unexpected(std::move(bloomA.error()));
        }
        sized_.bloomA = *bloomA;
        auto bloomB = createTarget(half, kHdrFormat, 1);
        if (!bloomB)
        {
            return std::unexpected(std::move(bloomB.error()));
        }
        sized_.bloomB = *bloomB;
        auto bright = createGroup(std::array{sized_.scene});
        if (!bright)
        {
            return std::unexpected(std::move(bright.error()));
        }
        sized_.bright = *bright;
        auto blurAcross = createGroup(std::array{sized_.bloomA});
        if (!blurAcross)
        {
            return std::unexpected(std::move(blurAcross.error()));
        }
        sized_.blurAcross = *blurAcross;
        auto blurDown = createGroup(std::array{sized_.bloomB});
        if (!blurDown)
        {
            return std::unexpected(std::move(blurDown.error()));
        }
        sized_.blurDown = *blurDown;
        auto toneMap = createGroup(std::array{sized_.scene, sized_.bloomA});
        if (!toneMap)
        {
            return std::unexpected(std::move(toneMap.error()));
        }
        sized_.toneMap = *toneMap;
        sized_.size = size;
        return {};
    }

    void PostEffects::destroySized() noexcept
    {
        device_->destroy(sized_.toneMap);
        device_->destroy(sized_.blurDown);
        device_->destroy(sized_.blurAcross);
        device_->destroy(sized_.bright);
        device_->destroy(sized_.bloomB);
        device_->destroy(sized_.bloomA);
        device_->destroy(sized_.sceneDepth);
        device_->destroy(sized_.scene);
        sized_ = {};
    }

    void PostEffects::addCubes(SceneFrame &frame) const
    {
        ngen::renderer::RenderToTextureAction action{sceneList_, sized_.scene, sized_.sceneDepth, {}};
        action.list.setCamera(sceneStage_, {kView, makeProjection(sized_.size)});
        action.list.setAmbient({0.05f, 0.05f, 0.05f});
        const uint32_t light = action.list.addLight(
            ngen::renderer::DirectionalLight{{-0.4f, -1.0f, -0.6f}, {1, 1, 1}, kLightIntensity});

        const float seconds = static_cast<float>(SDL_GetTicksNS() - startNs_) * 1e-9f;
        for (size_t i = 0; i < cubes_.size(); ++i)
        {
            const Matrix4 place = translation({(static_cast<float>(i) - 2.0f) * kSpacing, 0, 0});
            const float angle = kTurnSpeed * seconds + kPhaseStep * static_cast<float>(i);

            ngen::renderer::MeshItem item;
            item.stage = sceneStage_;
            item.material = cubes_[i];
            item.vertexBuffer = {cube_.vertices};
            item.indexBuffer = {cube_.indices, ngen::rhi::IndexType::Uint32};
            item.indexCount = kCubeIndexCount;
            item.world = multiply(place, multiply(rotationX(kTilt),
                                                  multiply(rotationY(angle),
                                                           scaling({kCubeScale, kCubeScale, kCubeScale}))));
            item.lights.indices[0] = light;
            item.lights.count = 1;
            action.list.add(item);
        }
        frame.actions.push_back(std::move(action));
    }

    std::expected<void, ngen::Error> PostEffects::addEffects(SceneFrame &frame) const
    {
        // One effect that draws to a texture, as an action of its own.
        struct Effect
        {
            ngen::rhi::TextureHandle target;
            ngen::rhi::PipelineHandle pipeline;
            ngen::rhi::BindGroupHandle group;
            std::array<float, 4> values;
        };
        // The blur's step between samples, in the bloom textures' (u, v).
        const PixelSize half = halfSize(sized_.size);
        const float across = kBlurRadius / static_cast<float>(half.width);
        const float down = kBlurRadius / static_cast<float>(half.height);
        const std::array<Effect, 3> effects = {{
            {sized_.bloomA, brightPipeline_, sized_.bright, {kBrightThreshold, 0, 0, 0}},
            {sized_.bloomB, blurPipeline_, sized_.blurAcross, {across, 0, 0, 0}},
            {sized_.bloomA, blurPipeline_, sized_.blurDown, {0, down, 0, 0}},
        }};

        ngen::renderer::FrameConstants &constants = renderer_->frameConstants();
        for (const Effect &effect : effects)
        {
            auto item = effectItem(constants, effectStage_, effect.pipeline, effect.group, effect.values);
            if (!item)
            {
                return std::unexpected(std::move(item.error()));
            }
            ngen::renderer::RenderToTextureAction action{effectList_, effect.target, {}, {}};
            action.list.add(*item);
            frame.actions.push_back(std::move(action));
        }
        auto toneMap = effectItem(constants, postProcess_, toneMapPipeline_, sized_.toneMap,
                                  {kExposure, kBloomStrength, 0, 0});
        if (!toneMap)
        {
            return std::unexpected(std::move(toneMap.error()));
        }
        frame.list.add(*toneMap);
        return {};
    }

    std::expected<void, ngen::Error> PostEffects::draw(SceneFrame &frame, const PixelSize size)
    {
        if (const PixelSize wanted = textureSize(size); wanted != sized_.size)
        {
            destroySized();
            if (auto made = createSized(wanted); !made)
            {
                return made;
            }
        }
        addCubes(frame);
        if (auto added = addEffects(frame); !added)
        {
            return added;
        }
        return sprites_.draw(frame, size);
    }

    void PostEffects::destroy() noexcept
    {
        // The sprites were created last, so they go first.
        sprites_.destroy();
        if (device_ == nullptr)
        {
            return;
        }
        // Destroying a null handle is ignored, so this also cleans up after a failed create or draw.
        destroySized();
        for (auto &cube : cubes_)
        {
            renderer_->materials().destroy(cube);
            cube = {};
        }
        device_->destroy(sampler_);
        device_->destroy(toneMapPipeline_);
        device_->destroy(blurPipeline_);
        device_->destroy(brightPipeline_);
        device_->destroy(shader_);
        device_->destroy(cube_.indices);
        device_->destroy(cube_.vertices);
        sampler_ = {};
        toneMapPipeline_ = {};
        blurPipeline_ = {};
        brightPipeline_ = {};
        shader_ = {};
        cube_ = {};
        device_ = nullptr;
        renderer_ = nullptr;
    }
} // namespace example
