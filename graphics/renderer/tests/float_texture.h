// Spec: tone-mapper. Behaviour changes go through it.
// A test's R16G16B16A16Float textures and the 16-bit floats of their texels, shared by the test programs that draw from
// such a texture.
#pragma once

#include <ngen/rhi/descriptions.h>
#include <ngen/rhi/device.h>
#include <ngen/rhi/handle.h>

#include <gtest/gtest.h>

#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace ngen::renderer::tests
{
    // The 16-bit float of a value from 0 up, rounded to the nearest, for values no smaller than a 16-bit float's
    // smallest normal one, and 0.
    [[nodiscard]] inline uint16_t halfFloat(const float value)
    {
        if (value == 0)
        {
            return 0;
        }
        int exponent = 0;
        const float fraction = std::frexp(value, &exponent); // from 0.5 up to 1
        const auto mantissa = static_cast<int>(std::lround((fraction * 2 - 1) * 1024));
        // A mantissa rounded up to 1024 carries into the exponent, as it should.
        return static_cast<uint16_t>(((exponent - 1 + 15) << 10) + mantissa);
    }

    // A float texture of the device's and of the size, its texel (x, y) being colourAt(x, y), an rgb with alpha 1; a
    // failure when it cannot be made or written.
    template <typename ColourAt>
    [[nodiscard]] rhi::TextureHandle makeFloatTexture(rhi::Device &device, const uint32_t width, const uint32_t height,
                                                      const ColourAt &colourAt)
    {
        std::vector<uint16_t> texels;
        for (uint32_t y = 0; y < height; ++y)
        {
            for (uint32_t x = 0; x < width; ++x)
            {
                const std::array<float, 3> colour = colourAt(x, y);
                texels.insert(texels.end(), {halfFloat(colour[0]), halfFloat(colour[1]), halfFloat(colour[2]),
                                             halfFloat(1)});
            }
        }
        const auto texture = device.createTexture({width, height, rhi::TextureFormat::R16G16B16A16Float});
        EXPECT_TRUE(texture.has_value());
        const rhi::TextureHandle handle = texture.value_or(rhi::TextureHandle{});
        EXPECT_TRUE(device.writeTexture(handle, std::as_bytes(std::span(texels))).has_value());
        return handle;
    }
} // namespace ngen::renderer::tests
