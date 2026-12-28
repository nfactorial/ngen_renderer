// Spec: tone-mapper. Behaviour changes go through it.
// The 16-bit floats of a test's R16G16B16A16Float texels, shared by the test programs that fill such a texture.
#pragma once

#include <cmath>
#include <cstdint>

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
} // namespace ngen::renderer::tests
