// Spec: material-build. Behaviour changes go through it.
#pragma once

#include <cstddef>
#include <cstdint>

namespace ngen::renderer
{
    // The bindings, in the material's group, of texture `index` and its sampler: a material's ParameterBlock puts its
    // values, when it has any, at binding 0 and its resources after them in declaration order, so texture i is at
    // 1 + 2i with parameters and 2i without, and its sampler is one more.
    constexpr uint32_t materialTextureBinding(const size_t index, const bool hasParameters)
    {
        return static_cast<uint32_t>(2 * index + (hasParameters ? 1 : 0));
    }

    constexpr uint32_t materialSamplerBinding(const size_t index, const bool hasParameters)
    {
        return materialTextureBinding(index, hasParameters) + 1;
    }
} // namespace ngen::renderer
