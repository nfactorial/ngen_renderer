// Spec: material-build. Behaviour changes go through it.
// A field the material does not have.
#include <ngen/renderer/material_layout.h>

#include <textured.h>

#include <array>

struct Parameters
{
    std::array<float, 4> glow;
};

NGEN_CHECK_MATERIAL_FIELD(Parameters, glow, textured_layout);
