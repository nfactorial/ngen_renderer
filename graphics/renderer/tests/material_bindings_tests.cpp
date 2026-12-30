// Spec: material-build. Behaviour changes go through it.
// The header under test comes first, to show it compiles on its own.
#include <ngen/renderer/material_bindings.h>

#include <gtest/gtest.h>

using namespace ngen::renderer;

TEST(MaterialBindingsTest, ResourceFieldBindingsStartAtOneWithParametersAndAtZeroWithout)
{
    EXPECT_EQ(materialResourceBinding(0, true), 1u);
    EXPECT_EQ(materialResourceBinding(7, true), 8u);
    EXPECT_EQ(materialResourceBinding(0, false), 0u);
    EXPECT_EQ(materialResourceBinding(7, false), 7u);
}
