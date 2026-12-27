// Spec: material-store. Behaviour changes go through it.
#include "vertex_input.h"

#include <cstdint>

namespace ngen::renderer
{
    namespace
    {
        // The forward shader's vertex layouts: one interleaved binding 0 of position, normal, tangent (with the
        // bitangent's sign in w), uv0 and, with two UV sets, uv1.
        constexpr uint32_t kOneUvSetStride = 48;
        constexpr uint32_t kTwoUvSetsStride = 56;
        constexpr uint32_t kUv0Offset = 40;
        constexpr uint32_t kUv1Offset = 48;
    } // namespace

    VertexInput vertexInput(const VertexLayout layout)
    {
        const bool twoUvSets = layout == VertexLayout::TwoUvSets;
        return {
            {{0, twoUvSets ? kTwoUvSetsStride : kOneUvSetStride}},
            {
                {0, 0, rhi::Format::R32G32B32Float, 0},     // position
                {1, 0, rhi::Format::R32G32B32Float, 12},    // normal
                {2, 0, rhi::Format::R32G32B32A32Float, 24}, // tangent
                {3, 0, rhi::Format::R32G32Float, kUv0Offset},
                // The vertex shader always reads uv1, so with one set it is fed uv0's bytes.
                {4, 0, rhi::Format::R32G32Float, twoUvSets ? kUv1Offset : kUv0Offset},
            },
        };
    }
} // namespace ngen::renderer
