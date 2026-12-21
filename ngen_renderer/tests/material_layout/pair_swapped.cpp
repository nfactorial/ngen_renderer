// Spec: material-build. Behaviour changes go through it.
// layout_pair's fields in the other order: the size still agrees, the fields do not.
#include <ngen/renderer/material_layout.h>

#include <pair.h>

#include <array>

struct Parameters
{
    std::array<float, 4> roughness;
    std::array<float, 4> albedo;
};

NGEN_CHECK_MATERIAL_SIZE(Parameters, pair_layout);
NGEN_CHECK_MATERIAL_FIELD(Parameters, albedo, pair_layout);
