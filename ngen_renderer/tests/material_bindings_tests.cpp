// Spec: material-build. Behaviour changes go through it.
// The header under test comes first, to show it compiles on its own.
#include <ngen/renderer/material_bindings.h>

#include <gtest/gtest.h>

using namespace ngen::renderer;

TEST(MaterialBindingsTest, TextureAndSamplerBindingsStartAtOneWithParametersAndAtZeroWithout)
{
    EXPECT_EQ(materialTextureBinding(0, true), 1u);
    EXPECT_EQ(materialSamplerBinding(0, true), 2u);
    EXPECT_EQ(materialTextureBinding(3, true), 7u);
    EXPECT_EQ(materialSamplerBinding(3, true), 8u);
    EXPECT_EQ(materialTextureBinding(0, false), 0u);
    EXPECT_EQ(materialSamplerBinding(0, false), 1u);
    EXPECT_EQ(materialTextureBinding(3, false), 6u);
    EXPECT_EQ(materialSamplerBinding(3, false), 7u);
}

TEST(MaterialBindingsTest, ResourceFieldBindingsStartAtOneWithParametersAndAtZeroWithout)
{
    EXPECT_EQ(materialResourceBinding(0, true), 1u);
    EXPECT_EQ(materialResourceBinding(5, true), 6u);
    EXPECT_EQ(materialResourceBinding(0, false), 0u);
    EXPECT_EQ(materialResourceBinding(5, false), 5u);
}
