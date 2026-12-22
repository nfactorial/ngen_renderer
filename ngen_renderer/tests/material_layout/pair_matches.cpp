// Spec: material-build. Behaviour changes go through it.
// A struct matching layout_pair's block of two values.
#include <ngen/renderer/material_layout.h>

#include <pair.h>

#include <array>

struct Parameters
{
    std::array<float, 4> albedo;
    std::array<float, 4> roughness;
};

NGEN_CHECK_MATERIAL_SIZE(Parameters, pair_layout);
NGEN_CHECK_MATERIAL_FIELD(Parameters, albedo, pair_layout);
NGEN_CHECK_MATERIAL_FIELD(Parameters, roughness, pair_layout);

static_assert(pair_layout::kParameterSize == 32);
static_assert(pair_layout::fields::albedo == ngen::renderer::MaterialField{0, 16});
static_assert(pair_layout::fields::roughness == ngen::renderer::MaterialField{16, 16});
