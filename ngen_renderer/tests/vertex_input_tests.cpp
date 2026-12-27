// Spec: material-store. Behaviour changes go through it.
// The bindings and attributes of each vertex layout, with the strides, formats and offsets written out.
#include "vertex_input.h"

#include <gtest/gtest.h>

#include <array>
#include <cstddef>
#include <cstdint>

using namespace ngen::renderer;
using namespace ngen::rhi;

namespace
{
    // One per-vertex binding 0 of that stride, and the five attributes of the layout, location 4 at uv1Offset.
    void expectVertexInput(const VertexInput &input, const uint32_t stride, const uint32_t uv1Offset)
    {
        ASSERT_EQ(input.bindings.size(), 1u);
        EXPECT_EQ(input.bindings[0].binding, 0u);
        EXPECT_EQ(input.bindings[0].stride, stride);
        EXPECT_FALSE(input.bindings[0].perInstance);

        const std::array<VertexAttribute, 5> attributes{{
            {0, 0, Format::R32G32B32Float, 0},
            {1, 0, Format::R32G32B32Float, 12},
            {2, 0, Format::R32G32B32A32Float, 24},
            {3, 0, Format::R32G32Float, 40},
            {4, 0, Format::R32G32Float, uv1Offset},
        }};
        ASSERT_EQ(input.attributes.size(), attributes.size());
        for (size_t i = 0; i < attributes.size(); ++i)
        {
            EXPECT_EQ(input.attributes[i].location, attributes[i].location) << "attribute " << i;
            EXPECT_EQ(input.attributes[i].binding, attributes[i].binding) << "attribute " << i;
            EXPECT_EQ(input.attributes[i].format, attributes[i].format) << "attribute " << i;
            EXPECT_EQ(input.attributes[i].offset, attributes[i].offset) << "attribute " << i;
        }
    }
} // namespace

TEST(VertexInput, OneUvSetFeedsLocation4Uv0sBytesInA48ByteVertex)
{
    expectVertexInput(vertexInput(VertexLayout::OneUvSet), 48, 40);
}

TEST(VertexInput, TwoUvSetsReadsUv1AfterUv0InA56ByteVertex)
{
    expectVertexInput(vertexInput(VertexLayout::TwoUvSets), 56, 48);
}
