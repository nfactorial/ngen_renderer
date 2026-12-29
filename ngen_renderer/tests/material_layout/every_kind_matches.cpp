// Spec: material-build. Behaviour changes go through it.
// Every resource of layout_every_kind, checked with the macros.
#include <ngen/renderer/material_layout.h>

#include <every_kind.h>

#include <algorithm>
#include <array>
#include <string_view>

struct Parameters
{
    float tint[4];
};

NGEN_CHECK_MATERIAL_SIZE(Parameters, every_kind_layout);
NGEN_CHECK_MATERIAL_FIELD(Parameters, tint, every_kind_layout);
NGEN_CHECK_MATERIAL_TEXTURE(0, line, Texture1D, 1, every_kind_layout);
NGEN_CHECK_MATERIAL_TEXTURE(1, lines, Texture1DArray, 1, every_kind_layout);
NGEN_CHECK_MATERIAL_TEXTURE(2, flat, Texture2D, 1, every_kind_layout);
NGEN_CHECK_MATERIAL_TEXTURE(3, layers, Texture2DArray, 1, every_kind_layout);
NGEN_CHECK_MATERIAL_TEXTURE(4, volume, Texture3D, 1, every_kind_layout);
NGEN_CHECK_MATERIAL_TEXTURE(5, sky, TextureCube, 1, every_kind_layout);
NGEN_CHECK_MATERIAL_TEXTURE(6, skies, TextureCubeArray, 1, every_kind_layout);
NGEN_CHECK_MATERIAL_RESOURCE(7, smooth, Sampler, 1, every_kind_layout);
NGEN_CHECK_MATERIAL_RESOURCE(8, items, StorageBuffer, 1, every_kind_layout);
NGEN_CHECK_MATERIAL_RESOURCE(9, bytes, StorageBuffer, 1, every_kind_layout);
NGEN_CHECK_MATERIAL_RESOURCE(10, texels, TexelBuffer, 1, every_kind_layout);
NGEN_CHECK_MATERIAL_TEXTURE(11, set, Texture2D, 4, every_kind_layout);
NGEN_CHECK_MATERIAL_RESOURCE(12, samplers, Sampler, 2, every_kind_layout);

// kLayout lists every resource in declaration order.
constexpr bool namesInOrder()
{
    constexpr std::array<std::string_view, 13> names{"line",   "lines",  "flat",  "layers",  "volume",
                                                     "sky",    "skies",  "smooth", "items",  "bytes",
                                                     "texels", "set",    "samplers"};
    return std::ranges::equal(every_kind_layout::kLayout.resources, names, {},
                              &ngen::renderer::NamedMaterialResource::name);
}
static_assert(namesInOrder());
