// Spec: material-build. Behaviour changes go through it.
// unlit_textured's struct with an extra field that changes its size.
#include <ngen/renderer/material_layout.h>

#include <textured.h>

#include <array>

struct Parameters
{
    std::array<float, 4> tint;
    float extra;
};

NGEN_CHECK_MATERIAL_SIZE(Parameters, textured_layout);
