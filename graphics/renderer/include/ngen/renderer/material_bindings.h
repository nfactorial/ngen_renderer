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
} // namespace ngen::renderer
