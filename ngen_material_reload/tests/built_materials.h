// Spec: material-reload. Behaviour changes go through it.
// The test materials as the build made them.
#pragma once

#include "spirv_file.h"

#include "helped_model_material_layout.h"
#include "layout_array_layout.h"
#include "layout_every_kind_layout.h"
#include "layout_not_a_struct_layout.h"
#include "layout_pair_layout.h"
#include "layout_values_layout.h"
#include "matrix_rows_layout.h"
#include "standard_plain_layout.h"
#include "standard_probe_layout.h"
#include "test_model_material_layout.h"
#include "unlit_helpers_layout.h"
#include "unlit_probe_layout.h"
#include "unlit_probe_swapped_layout.h"
#include "unlit_texture_only_layout.h"
#include "unlit_textured_layout.h"

#include <ngen/renderer/material_layout.h>

#include <gtest/gtest.h>

#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

namespace ngen::renderer::tests
{
    // A test material's name, and what its layout header says of it.
    struct BuiltMaterial
    {
        std::string_view name;
        MaterialSource source;
        MaterialLayout layout;
    };

    inline constexpr BuiltMaterial kUnlitProbe{"unlit_probe", unlit_probe_layout::kSource, unlit_probe_layout::kLayout};
    inline constexpr BuiltMaterial kUnlitProbeSwapped{"unlit_probe_swapped", unlit_probe_swapped_layout::kSource,
                                                      unlit_probe_swapped_layout::kLayout};
    inline constexpr BuiltMaterial kUnlitTextured{"unlit_textured", unlit_textured_layout::kSource,
                                                  unlit_textured_layout::kLayout};
    inline constexpr BuiltMaterial kUnlitTextureOnly{"unlit_texture_only", unlit_texture_only_layout::kSource,
                                                     unlit_texture_only_layout::kLayout};
    inline constexpr BuiltMaterial kUnlitHelpers{"unlit_helpers", unlit_helpers_layout::kSource,
                                                 unlit_helpers_layout::kLayout};
    inline constexpr BuiltMaterial kStandardProbe{"standard_probe", standard_probe_layout::kSource,
                                                  standard_probe_layout::kLayout};
    inline constexpr BuiltMaterial kStandardPlain{"standard_plain", standard_plain_layout::kSource,
                                                  standard_plain_layout::kLayout};
    inline constexpr BuiltMaterial kTestModel{"test_model_material", test_model_material_layout::kSource,
                                              test_model_material_layout::kLayout};
    inline constexpr BuiltMaterial kHelpedModel{"helped_model_material", helped_model_material_layout::kSource,
                                                helped_model_material_layout::kLayout};
    inline constexpr BuiltMaterial kEveryKind{"layout_every_kind", layout_every_kind_layout::kSource,
                                              layout_every_kind_layout::kLayout};
    inline constexpr BuiltMaterial kValues{"layout_values", layout_values_layout::kSource, layout_values_layout::kLayout};
    inline constexpr BuiltMaterial kNotAStruct{"layout_not_a_struct", layout_not_a_struct_layout::kSource,
                                               layout_not_a_struct_layout::kLayout};
    inline constexpr BuiltMaterial kPair{"layout_pair", layout_pair_layout::kSource, layout_pair_layout::kLayout};
    inline constexpr BuiltMaterial kArray{"layout_array", layout_array_layout::kSource, layout_array_layout::kLayout};
    inline constexpr BuiltMaterial kMatrixRows{"matrix_rows", matrix_rows_layout::kSource, matrix_rows_layout::kLayout};

    // The SPIR-V the build made of it.
    inline std::vector<std::byte> builtSpirv(const BuiltMaterial &material)
    {
        const std::string path = NGEN_TEST_MATERIAL_DIRECTORY "/" + std::string(material.name) + ".spv";
        std::vector<std::byte> spirv = rhi::vulkan::test_support::loadSpirv(path.c_str());
        EXPECT_FALSE(spirv.empty()) << "the compiled material is missing: " << path;
        return spirv;
    }
} // namespace ngen::renderer::tests
