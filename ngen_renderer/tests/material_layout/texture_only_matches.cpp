// Spec: material-build. Behaviour changes go through it.
// A block of one texture and no values: no parameter size, and the texture at binding 0.
#include <ngen/renderer/material_layout.h>

#include <texture_only.h>

NGEN_CHECK_MATERIAL_TEXTURE(0, baseTexture, baseSampler, texture_only_layout);

static_assert(texture_only_layout::kParameterSize == 0);
static_assert(texture_only_layout::resources::baseTexture ==
              ngen::renderer::MaterialResource{0, ngen::rhi::BindingKind::SampledTexture});
