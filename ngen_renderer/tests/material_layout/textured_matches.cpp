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
NGEN_CHECK_MATERIAL_TEXTURE(0, baseTexture, Texture2D, 1, textured_layout);
NGEN_CHECK_MATERIAL_RESOURCE(1, baseSampler, Sampler, 1, textured_layout);
NGEN_CHECK_MATERIAL_TEXTURE(2, maskTexture, Texture2D, 1, textured_layout);
NGEN_CHECK_MATERIAL_RESOURCE(3, maskSampler, Sampler, 1, textured_layout);

// The values the layout gives, from the material's reflection.
static_assert(textured_layout::kParameterSize == 16);
static_assert(textured_layout::fields::tint == ngen::renderer::MaterialField{0, 16});
static_assert(textured_layout::resources::baseTexture ==
              ngen::rhi::LayoutBinding{1, ngen::rhi::BindingKind::SampledTexture, 1, ngen::rhi::TextureDimension::Texture2D});
static_assert(textured_layout::resources::baseSampler ==
              ngen::rhi::LayoutBinding{2, ngen::rhi::BindingKind::Sampler, 1, ngen::rhi::TextureDimension::Texture2D});
static_assert(textured_layout::resources::maskTexture ==
              ngen::rhi::LayoutBinding{3, ngen::rhi::BindingKind::SampledTexture, 1, ngen::rhi::TextureDimension::Texture2D});
static_assert(textured_layout::resources::maskSampler ==
              ngen::rhi::LayoutBinding{4, ngen::rhi::BindingKind::Sampler, 1, ngen::rhi::TextureDimension::Texture2D});

// The whole layout as one value: each entry is the constant of its name, in declaration order.
using Field = ngen::renderer::NamedMaterialField;
using Resource = ngen::renderer::NamedMaterialResource;
static_assert(textured_layout::kLayout.parameterSize == 16);
static_assert(textured_layout::kLayout.fields.size() == 1);
static_assert(textured_layout::kLayout.fields[0] == Field{"tint", {0, 16}});
static_assert(textured_layout::kLayout.resources.size() == 4);
static_assert(textured_layout::kLayout.resources[0] ==
              Resource{"baseTexture", textured_layout::resources::baseTexture});
static_assert(textured_layout::kLayout.resources[1] ==
              Resource{"baseSampler", textured_layout::resources::baseSampler});
static_assert(textured_layout::kLayout.resources[2] ==
              Resource{"maskTexture", textured_layout::resources::maskTexture});
static_assert(textured_layout::kLayout.resources[3] ==
              Resource{"maskSampler", textured_layout::resources::maskSampler});

// What the material was built from and with, as one value: kSource's paths, and kLayout's entries themselves.
static_assert(textured_layout::kBuild.source.material == textured_layout::kSource.material);
static_assert(textured_layout::kBuild.source.model == textured_layout::kSource.model);
static_assert(textured_layout::kBuild.layout.parameterSize == 16);
static_assert(textured_layout::kBuild.layout.fields.data() == textured_layout::kLayout.fields.data() &&
              textured_layout::kBuild.layout.fields.size() == 1);
static_assert(textured_layout::kBuild.layout.resources.data() == textured_layout::kLayout.resources.data() &&
              textured_layout::kBuild.layout.resources.size() == 4);

// A built-in model has no source of its own to name; material_layout.cmake checks the material's path.
static_assert(textured_layout::kSource.model.empty());
