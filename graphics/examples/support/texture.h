// Spec: example. Behaviour changes go through it.
#pragma once

#include <ngen/error.h>
#include <ngen/platform/window.h>
#include <ngen/rhi/descriptions.h>
#include <ngen/rhi/device.h>
#include <ngen/rhi/handle.h>

#include <cstddef>
#include <expected>
#include <span>

namespace example
{
    // The size the window's is taken as: each side at least 1 and at most what a texture can be.
    [[nodiscard]] ngen::platform::PixelSize textureSize(ngen::platform::PixelSize window);

    // A texture of that description holding `pixels`. On failure nothing is left on the device.
    [[nodiscard]] std::expected<ngen::rhi::TextureHandle, ngen::Error> createFilledTexture(
        ngen::rhi::Device &device, const ngen::rhi::TextureDescription &description,
        std::span<const std::byte> pixels);
} // namespace example
