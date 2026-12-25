// Spec: material-build. Behaviour changes go through it.
#pragma once

#include <cstddef>
#include <cstdint>

namespace ngen::renderer
{
    // The binding, in the material's group, of the block's resource field `index`, counted from 0 in declaration order:
    // a material's ParameterBlock puts its values, when it has any, at binding 0 and its resources after them, one
    // binding for each field, an array included.
    constexpr uint32_t materialResourceBinding(const size_t index, const bool hasParameters)
    {
        return static_cast<uint32_t>(index + (hasParameters ? 1 : 0));
    }

    // The bindings of texture `index` and its sampler in a block whose resources are textures and samplers in pairs:
    // texture i is at 1 + 2i with parameters and 2i without, and its sampler is one more.
    constexpr uint32_t materialTextureBinding(const size_t index, const bool hasParameters)
    {
        return materialResourceBinding(2 * index, hasParameters);
    }

    constexpr uint32_t materialSamplerBinding(const size_t index, const bool hasParameters)
    {
        return materialTextureBinding(index, hasParameters) + 1;
    }
} // namespace ngen::renderer
