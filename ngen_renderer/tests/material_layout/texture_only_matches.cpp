// Spec: material-build. Behaviour changes go through it.
// A block of one texture and no values: no parameter size, and the texture at binding 0.
#include <ngen/renderer/material_layout.h>

#include <texture_only.h>

NGEN_CHECK_MATERIAL_TEXTURE(0, baseTexture, Texture2D, 1, texture_only_layout);
NGEN_CHECK_MATERIAL_RESOURCE(1, baseSampler, Sampler, 1, texture_only_layout);

static_assert(texture_only_layout::kParameterSize == 0);
static_assert(texture_only_layout::resources::baseTexture ==
              ngen::rhi::LayoutBinding{0, ngen::rhi::BindingKind::SampledTexture});

// Resources alone: kLayout has both, and no field.
static_assert(texture_only_layout::kLayout.parameterSize == 0);
static_assert(texture_only_layout::kLayout.fields.empty());
static_assert(texture_only_layout::kLayout.resources.size() == 2);
static_assert(texture_only_layout::kLayout.resources[0].name == "baseTexture");
static_assert(texture_only_layout::kLayout.resources[1].name == "baseSampler");
