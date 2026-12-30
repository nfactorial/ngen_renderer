// Spec: material-store. Behaviour changes go through it.
#pragma once

#include <ngen/renderer/material.h>
#include <ngen/rhi/descriptions.h>

#include <vector>

namespace ngen::renderer
{
    // How a pipeline reads vertices: a GraphicsPipelineDescription's fields of the same names.
    struct VertexInput
    {
        std::vector<rhi::VertexBinding> bindings;
        std::vector<rhi::VertexAttribute> attributes;
    };

    // Those of the forward shader's vertex layout of that name, the attributes in order of location.
    [[nodiscard]] VertexInput vertexInput(VertexLayout layout);
} // namespace ngen::renderer
