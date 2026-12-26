// Spec: material-build. Behaviour changes go through it.
#pragma once

#include <ngen/renderer/material_bindings.h>
#include <ngen/rhi/descriptions.h>

#include <cstddef>
#include <cstdint>

// The C++ side of the header ngen_compile_material writes with LAYOUT_HEADER: the value types it uses, and the macros a
// game puts beside its parameter struct and resources so a disagreement with the material stops the build.
namespace ngen::renderer
{
    struct MaterialField
    {
        uint32_t offset = 0;
        uint32_t size = 0;

        bool operator==(const MaterialField &) const = default;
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

// layout::resources::field is the block's resource field `index` (counted from 0 in declaration order), a SampledTexture
// of TextureDimension::dimension and `count` elements (1 when not an array).
#define NGEN_CHECK_MATERIAL_TEXTURE(index, field, dimension, count, layout) \
    static_assert(layout::resources::field == \
                      ::ngen::rhi::LayoutBinding{ \
                          ::ngen::renderer::materialResourceBinding(index, layout::kParameterSize != 0), \
                          ::ngen::rhi::BindingKind::SampledTexture, count, ::ngen::rhi::TextureDimension::dimension}, \
                  "NGEN_CHECK_MATERIAL_TEXTURE: " #field " in " #layout " is not resource " #index \
                  ", a " #dimension " texture of count " #count)

// The same for a resource of any other kind, BindingKind::kind.
#define NGEN_CHECK_MATERIAL_RESOURCE(index, field, kind, count, layout) \
    static_assert(layout::resources::field == \
                      ::ngen::rhi::LayoutBinding{ \
                          ::ngen::renderer::materialResourceBinding(index, layout::kParameterSize != 0), \
                          ::ngen::rhi::BindingKind::kind, count}, \
                  "NGEN_CHECK_MATERIAL_RESOURCE: " #field " in " #layout " is not resource " #index ", a " #kind \
                  " of count " #count)
