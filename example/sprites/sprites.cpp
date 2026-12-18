// Spec: example. Behaviour changes go through it.
#include "sprites.h"

#include <ngen/rhi/descriptions.h>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <utility>

namespace
{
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
    Sprites::~Sprites()
    {
        destroy();
    }

    std::expected<void, ngen::Error> Sprites::create(ngen::rhi::Device &device, ngen::renderer::Renderer &renderer)
    {
        using namespace ngen::rhi;

        device_ = &device;

        const auto ui = renderer.stage("UI");
        if (!ui)
        {
            return std::unexpected(ngen::makeError(ngen::ErrorCode::Internal, "the renderer has no UI stage"));
        }
        ui_ = *ui;

        const auto makeTexture = [&device](const Pixels &pixels) -> std::expected<TextureHandle, ngen::Error>
        {
            auto texture = device.createTexture({kTextureSize, kTextureSize, TextureFormat::R8G8B8A8Unorm});
            if (!texture)
            {
                return texture;
            }
            if (auto written = device.writeTexture(*texture, std::as_bytes(std::span(pixels))); !written)
            {
                device.destroy(*texture);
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

        auto sampler = device.createSampler(
            {Filter::Nearest, Filter::Nearest, AddressMode::Repeat, AddressMode::Repeat});
        if (!sampler)
        {
            return std::unexpected(std::move(sampler.error()));
        }
        sampler_ = *sampler;
        return {};
    }

    void Sprites::draw(ngen::renderer::RenderList &list, ngen::platform::PixelSize) const
    {
        ngen::renderer::Sprite sprite;
        sprite.stage = ui_;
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

    void Sprites::destroy() noexcept
    {
        if (device_ == nullptr)
        {
            return;
        }
        // Destroying a null handle is ignored, so this also cleans up after a failed create.
        device_->destroy(sampler_);
        device_->destroy(stripes_);
        device_->destroy(checkerboard_);
        sampler_ = {};
        stripes_ = {};
        checkerboard_ = {};
        device_ = nullptr;
    }
} // namespace example
