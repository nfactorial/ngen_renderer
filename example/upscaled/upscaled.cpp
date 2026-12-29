// Spec: example-upscaled. Behaviour changes go through it.
//
// Drawing a scene below the display's resolution: how a frame goes from the scene's texture to the window.
//
// 1. The scene (here the die) is drawn by a render-to-texture action into a colour and a depth texture of the render
//    size: the window's shape, at the largest size within the maximum asked for that is not above the window's
//    (renderSize). Those two textures have the samples asked for, and follow the render size rather than the window.
// 2. The camera's projection is that of the window's size, the shape the scene is seen in once stretched.
// 3. The main stage list's PostProcess stage draws one sprite of the colour texture over the whole window, at the
//    window's size. Its sampler's linear filter does the upscaling.
// 4. What must stay sharp (here the sprites example's sprites) is drawn after it, in the UI stage, straight to the
//    window at the window's own resolution.
//
// The frame is drawn the same way when the render size is the window's own.
#include "upscaled.h"

#include "../support/die.h"
#include "../support/matrix.h"
#include "../support/parameters.h"
#include "../support/projection.h"

#include <die_material_layout.h>

#include <ngen/renderer/material_layout.h>

#include <SDL3/SDL.h>

#include <algorithm>
#include <array>
#include <charconv>
#include <optional>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>

namespace
{
    using ngen::platform::PixelSize;
    using ngen::rhi::TextureFormat;

    constexpr const char *kSceneListName = "Scene";
    constexpr TextureFormat kSceneFormat = TextureFormat::R8G8B8A8Unorm;

    // Tunables.
    constexpr float kTurnSpeed = 0.6f; // rad/s about Y
    constexpr std::array<float, 3> kAlbedo = {0.6f, 0.05f, 0.05f};
    constexpr float kRoughness = 0.4f;
    constexpr std::array<float, 3> kSpotAlbedo = {0.9f, 0.9f, 0.9f};
    constexpr std::array<float, 3> kAmbient = {0.05f, 0.05f, 0.05f};
    constexpr float kLightIntensity = 3.0f;
    constexpr std::array<float, 4> kClearColor = {0.02f, 0.02f, 0.03f, 1.0f};

    constexpr std::array<float, 3> kLightDirection = {-0.4f, -1.0f, -0.6f};
    constexpr float kTilt = 0.5f;           // rad about X
    constexpr float kCameraDistance = 3.0f; // along +Z, looking down -Z with +Y up

    // The bytes of the material's parameter block, checked against the layout ngen_compile_material wrote for it, as
    // are the block's texture and sampler, so changing the block in die_material.slang without this fails the build.
    struct DieParameters
    {
        std::array<float, 4> albedoRoughness; // rgb the die's albedo, a its roughness
        std::array<float, 4> spotAlbedo;      // rgb the spots' albedo, a 0
    };

    NGEN_CHECK_MATERIAL_SIZE(DieParameters, die_material_layout);
    NGEN_CHECK_MATERIAL_FIELD(DieParameters, albedoRoughness, die_material_layout);
    NGEN_CHECK_MATERIAL_FIELD(DieParameters, spotAlbedo, die_material_layout);
    NGEN_CHECK_MATERIAL_TEXTURE(0, spots, Texture2D, 1, die_material_layout);
    NGEN_CHECK_MATERIAL_RESOURCE(1, spotsSampler, Sampler, 1, die_material_layout);

    constexpr DieParameters kParameters = {{kAlbedo[0], kAlbedo[1], kAlbedo[2], kRoughness},
                                           {kSpotAlbedo[0], kSpotAlbedo[1], kSpotAlbedo[2], 0.0f}};

    constexpr const char *kMaxSizeArgument = "--max-size";
    constexpr const char *kSamplesArgument = "--samples";

    // The number `text` is, when it is decimal digits alone and fits.
    std::optional<uint32_t> wholeNumber(const std::string_view text)
    {
        uint32_t number = 0;
        const char *const end = text.data() + text.size();
        const auto [stopped, error] = std::from_chars(text.data(), end, number);
        if (error != std::errc{} || stopped != end)
        {
            return std::nullopt;
        }
        return number;
    }

    // <width>x<height>, each from 1 to the largest a texture can be.
    std::optional<PixelSize> maximumSize(const std::string_view text)
    {
        const size_t separator = text.find('x');
        if (separator == std::string_view::npos)
        {
            return std::nullopt;
        }
        const auto width = wholeNumber(text.substr(0, separator));
        const auto height = wholeNumber(text.substr(separator + 1));
        const auto fits = [](const std::optional<uint32_t> side) {
            return side && *side >= 1 && *side <= ngen::rhi::kMaxTextureSize;
        };
        if (!fits(width) || !fits(height))
        {
            return std::nullopt;
        }
        return PixelSize{*width, *height};
    }

    std::optional<uint32_t> samples(const std::string_view text)
    {
        if (text == "1" || text == "2" || text == "4" || text == "8")
        {
            return wholeNumber(text);
        }
        return std::nullopt;
    }

    // numerator / denominator rounded to the nearest whole number, halves up, and at least 1.
    uint32_t roundedSide(const uint64_t numerator, const uint32_t denominator)
    {
        const uint64_t remainder = numerator % denominator;
        const uint64_t rounded = numerator / denominator + (remainder * 2 >= denominator ? 1 : 0);
        return static_cast<uint32_t>(std::max<uint64_t>(rounded, 1));
    }

    // The size the window's is taken as: each side at least 1.
    PixelSize atLeastOne(const PixelSize window)
    {
        return {std::max(window.width, 1u), std::max(window.height, 1u)};
    }
} // namespace

namespace example
{
    std::expected<UpscaledOptions, ngen::Error> parseUpscaledOptions(const std::span<const char *const> arguments)
    {
        const auto invalid = [](std::string message) {
            return std::unexpected(ngen::makeError(ngen::ErrorCode::InvalidArgument, std::move(message)));
        };

        UpscaledOptions options;
        for (size_t i = 0; i < arguments.size(); i += 2)
        {
            const std::string_view name = arguments[i];
            const bool isMaxSize = name == kMaxSizeArgument;
            if (!isMaxSize && name != kSamplesArgument)
            {
                return invalid("unknown argument '" + std::string(name) + "': the arguments are " + kMaxSizeArgument +
                               " <width>x<height> and " + kSamplesArgument + " <n>");
            }
            const bool hasValue = i + 1 < arguments.size();
            const std::string_view value = hasValue ? arguments[i + 1] : "";
            // What an error says was there, built only for one.
            const auto got = [hasValue, value] {
                return hasValue ? "got '" + std::string(value) + "'" : std::string("no value was given");
            };
            if (isMaxSize)
            {
                const auto maximum = maximumSize(value);
                if (!maximum)
                {
                    return invalid(std::string(name) + " takes <width>x<height>, each a whole number from 1 to " +
                                   std::to_string(ngen::rhi::kMaxTextureSize) + ": " + got());
                }
                options.maximum = *maximum;
            }
            else
            {
                const auto sampleCount = samples(value);
                if (!sampleCount)
                {
                    return invalid(std::string(name) + " takes 1, 2, 4 or 8: " + got());
                }
                options.sampleCount = *sampleCount;
            }
        }
        return options;
    }

    PixelSize renderSize(const PixelSize window, const PixelSize maximum)
    {
        const PixelSize whole = atLeastOne(window);
        if (whole.width <= maximum.width && whole.height <= maximum.height)
        {
            return whole;
        }
        // Products of two 32-bit sides, which 64 bits hold.
        const uint64_t widthByMaximum = uint64_t{whole.width} * maximum.height;
        const uint64_t heightByMaximum = uint64_t{whole.height} * maximum.width;
        if (widthByMaximum >= heightByMaximum)
        {
            return {maximum.width, roundedSide(heightByMaximum, whole.width)};
        }
        return {roundedSide(widthByMaximum, whole.height), maximum.height};
    }

    ngen::renderer::RendererConfiguration upscaledConfiguration(const uint32_t sampleCount)
    {
        ngen::renderer::RendererConfiguration configuration;
        configuration.textureLists = {
            {kSceneListName, {kSceneFormat, sampleCount}, {{"Opaque", true}}, kClearColor}};
        return configuration;
    }

    Upscaled::Upscaled(std::vector<std::byte> materialBytes, const UpscaledOptions &options)
        : materialBytes_(std::move(materialBytes)), options_(options)
    {
    }

    Upscaled::~Upscaled()
    {
        destroy();
    }

    std::expected<void, ngen::Error> Upscaled::create(ngen::rhi::Device &device, ngen::renderer::Renderer &renderer)
    {
        using namespace ngen::rhi;

        device_ = &device;
        renderer_ = &renderer;
        startNs_ = SDL_GetTicksNS();

        const auto sceneList = renderer.stageList(kSceneListName);
        if (!sceneList)
        {
            return std::unexpected(
                ngen::makeError(ngen::ErrorCode::Internal, "the renderer has no Scene stage list"));
        }
        sceneList_ = *sceneList;

        const auto sceneOpaque = renderer.stage("Opaque", sceneList_);
        const auto postProcess = renderer.stage("PostProcess");
        if (!sceneOpaque || !postProcess)
        {
            return std::unexpected(ngen::makeError(ngen::ErrorCode::Internal,
                                                   "the renderer lacks a stage the upscaled example draws in"));
        }
        sceneOpaque_ = *sceneOpaque;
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

        ngen::renderer::MaterialDescription description;
        description.spirv = materialBytes_;
        description.parameters = parameterBytes(kParameters);
        // The block's resources, in declaration order.
        description.resources = {{.elements = {spots_}}, {.elements = {sampler_}}};
        description.vertexLayout = ngen::renderer::VertexLayout::TwoUvSets;
        description.stageLists = {sceneList_};
        auto material = renderer.materials().create(description);
        if (!material)
        {
            return std::unexpected(std::move(material.error()));
        }
        material_ = *material;

        return sprites_.create(device, renderer);
    }

    // Each handle is kept as soon as it is made, so destroySized releases what a failure leaves.
    std::expected<void, ngen::Error> Upscaled::createSized(const PixelSize size)
    {
        ngen::rhi::TextureDescription description{size.width, size.height, kSceneFormat};
        description.renderTarget = true;
        description.sampleCount = options_.sampleCount;
        auto color = device_->createTexture(description);
        if (!color)
        {
            return std::unexpected(std::move(color.error()));
        }
        sized_.color = *color;
        description.format = TextureFormat::Depth;
        auto depth = device_->createTexture(description);
        if (!depth)
        {
            return std::unexpected(std::move(depth.error()));
        }
        sized_.depth = *depth;
        sized_.size = size;
        return {};
    }

    void Upscaled::destroySized() noexcept
    {
        device_->destroy(sized_.depth);
        device_->destroy(sized_.color);
        sized_ = {};
    }

    void Upscaled::addDie(SceneFrame &frame, const PixelSize window) const
    {
        ngen::renderer::RenderToTextureAction &action = frame.addAction(sceneList_, sized_.color, sized_.depth);
        action.list.setCamera(sceneOpaque_, {translation({0, 0, -kCameraDistance}), makeProjection(window)});
        action.list.setAmbient(kAmbient);

        const float seconds = static_cast<float>(SDL_GetTicksNS() - startNs_) * 1e-9f;
        ngen::renderer::MeshItem item;
        item.stage = sceneOpaque_;
        item.material = material_;
        item.vertexBuffer = {die_.vertices};
        item.vertexLayout = ngen::renderer::VertexLayout::TwoUvSets;
        item.indexBuffer = {die_.indices, ngen::rhi::IndexType::Uint32};
        item.indexCount = kCubeIndexCount;
        item.world = multiply(rotationX(kTilt), rotationY(kTurnSpeed * seconds));
        item.lights.indices[0] =
            action.list.addLight(ngen::renderer::DirectionalLight{kLightDirection, {1, 1, 1}, kLightIntensity});
        item.lights.count = 1;
        action.list.add(item);
    }

    std::expected<void, ngen::Error> Upscaled::draw(SceneFrame &frame, const PixelSize size)
    {
        const PixelSize window = atLeastOne(size);
        if (const PixelSize wanted = renderSize(window, options_.maximum); wanted != sized_.size)
        {
            destroySized();
            if (auto made = createSized(wanted); !made)
            {
                return made;
            }
        }

        addDie(frame, window);

        // The sprite is the window's size and its texture the render size: stretching one over the other upscales.
        ngen::renderer::Sprite upscaled;
        upscaled.stage = postProcess_;
        upscaled.layer = 0;
        upscaled.texture = sized_.color;
        upscaled.sampler = sampler_;
        upscaled.position = {0, 0};
        upscaled.size = {static_cast<float>(window.width), static_cast<float>(window.height)};
        frame.list.add(upscaled);

        return sprites_.draw(frame, size);
    }

    std::vector<SceneMaterial> Upscaled::materials() const
    {
        std::vector<SceneMaterial> materials = sprites_.materials();
        if (!material_.isNull())
        {
            materials.push_back({material_, die_material_layout::kSource, die_material_layout::kLayout});
        }
        return materials;
    }

    void Upscaled::destroy() noexcept
    {
        // The sprites were created last, so they go first.
        sprites_.destroy();
        if (device_ == nullptr)
        {
            return;
        }
        // Destroying a null handle is ignored, so this also cleans up after a failed create or draw.
        destroySized();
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
