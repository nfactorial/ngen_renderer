// Spec: material-build. Behaviour changes go through it.
// A struct matching unlit_textured's block, checked with every macro.
// The generated header comes first, with nothing of ngen's before it, to show it compiles on its own.
#include <textured.h>

#include <array>

struct Parameters
{
    std::array<float, 4> tint;
};

NGEN_CHECK_MATERIAL_SIZE(Parameters, textured_layout);
NGEN_CHECK_MATERIAL_FIELD(Parameters, tint, textured_layout);
NGEN_CHECK_MATERIAL_TEXTURE(0, baseTexture, baseSampler, textured_layout);
NGEN_CHECK_MATERIAL_TEXTURE(1, maskTexture, maskSampler, textured_layout);

// The values the layout gives, from the material's reflection.
static_assert(textured_layout::kParameterSize == 16);
static_assert(textured_layout::fields::tint == ngen::renderer::MaterialField{0, 16});
static_assert(textured_layout::resources::baseTexture ==
              ngen::renderer::MaterialResource{1, ngen::rhi::BindingKind::SampledTexture});
static_assert(textured_layout::resources::baseSampler ==
              ngen::renderer::MaterialResource{2, ngen::rhi::BindingKind::Sampler});
static_assert(textured_layout::resources::maskTexture ==
              ngen::renderer::MaterialResource{3, ngen::rhi::BindingKind::SampledTexture});
static_assert(textured_layout::resources::maskSampler ==
              ngen::renderer::MaterialResource{4, ngen::rhi::BindingKind::Sampler});
