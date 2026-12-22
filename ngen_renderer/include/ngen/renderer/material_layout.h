// Spec: material-build. Behaviour changes go through it.
#pragma once

#include <ngen/renderer/material_bindings.h>
#include <ngen/rhi/descriptions.h>

#include <cstddef>
#include <cstdint>

// The C++ side of the header ngen_compile_material writes with LAYOUT_HEADER: the value types it uses, and the macros a
// game puts beside its parameter struct and textures so a disagreement with the material stops the build.
namespace ngen::renderer
{
    struct MaterialField
    {
        uint32_t offset = 0;
        uint32_t size = 0;

        bool operator==(const MaterialField &) const = default;
    };

    struct MaterialResource
    {
        uint32_t binding = 0;
        rhi::BindingKind kind = rhi::BindingKind::SampledTexture;

        bool operator==(const MaterialResource &) const = default;
    };
} // namespace ngen::renderer

// Each macro is one static_assert, so a mismatch stops the build at the game's own line. Together they promise that the
// total size and every checked field agree with the layout; a member added inside padding, leaving both unchanged, is
// not detected. A field or resource the material lacks fails to compile as an unknown name in the layout's namespace.

// sizeof(Type) equals layout::kParameterSize.
#define NGEN_CHECK_MATERIAL_SIZE(Type, layout) \
    static_assert(sizeof(Type) == layout::kParameterSize, \
                  "NGEN_CHECK_MATERIAL_SIZE: sizeof(" #Type ") differs from " #layout "::kParameterSize")

// Type::field has the offset and size of layout::fields::field.
#define NGEN_CHECK_MATERIAL_FIELD(Type, field, layout) \
    static_assert(offsetof(Type, field) == layout::fields::field.offset && \
                      sizeof(Type::field) == layout::fields::field.size, \
                  "NGEN_CHECK_MATERIAL_FIELD: " #Type "::" #field " differs from " #layout "::fields::" #field)

// layout::resources::texture and sampler are texture `index` and its sampler, as the material store binds them.
#define NGEN_CHECK_MATERIAL_TEXTURE(index, texture, sampler, layout) \
    static_assert(layout::resources::texture == \
                          ::ngen::renderer::MaterialResource{ \
                              ::ngen::renderer::materialTextureBinding(index, layout::kParameterSize != 0), \
                              ::ngen::rhi::BindingKind::SampledTexture} && \
                      layout::resources::sampler == \
                          ::ngen::renderer::MaterialResource{ \
                              ::ngen::renderer::materialSamplerBinding(index, layout::kParameterSize != 0), \
                              ::ngen::rhi::BindingKind::Sampler}, \
                  "NGEN_CHECK_MATERIAL_TEXTURE: " #texture " and " #sampler " in " #layout \
                  " are not texture " #index " and its sampler")
