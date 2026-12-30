// Spec: material-reload. Behaviour changes go through it.
#include "material_compiler.h"

#include "error_mentions.h"
#include "material_folder.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <optional>
#include <ostream>
#include <string>
#include <utility>
#include <vector>

using namespace ngen::renderer;
using namespace ngen::renderer::tests;

namespace ngen::renderer::tests
{
    // Names a parameterised test's material when it fails.
    void PrintTo(const TestMaterial &material, std::ostream *const stream)
    {
        *stream << material.name;
    }
} // namespace ngen::renderer::tests

namespace
{
    // The compiler is made once for all the tests, because starting Slang takes over 100 ms.
    class MaterialCompilerTest : public ::testing::Test
    {
    protected:
        static void SetUpTestSuite()
        {
            auto created = MaterialCompiler::create();
            ASSERT_TRUE(created.has_value()) << created.error().message;
            compiler_.emplace(std::move(*created));
        }

        static void TearDownTestSuite()
        {
            compiler_.reset();
        }

        [[nodiscard]] static MaterialCompiler &compiler()
        {
            return *compiler_;
        }

    private:
        static inline std::optional<MaterialCompiler> compiler_;
    };

    class UneditedMaterialTest : public MaterialCompilerTest, public ::testing::WithParamInterface<TestMaterial>
    {
    };

    class EditedMaterialTest : public MaterialCompilerTest
    {
    protected:
        // Compiles the folder's copy of the material, the build's layout being expected of it.
        [[nodiscard]] Compilation compile(const TestMaterial &material)
        {
            return compiler().compile(folder.source(material).view(), material.layout);
        }

        MaterialFolder folder;
    };

    // The names of the SPIR-V's entry points, in order.
    std::vector<std::string> entryPoints(const std::vector<std::byte> &spirv)
    {
        constexpr size_t kHeaderWords = 5;
        constexpr uint32_t kOpEntryPoint = 15;
        std::vector<uint32_t> words(spirv.size() / sizeof(uint32_t));
        std::memcpy(words.data(), spirv.data(), words.size() * sizeof(uint32_t));
        std::vector<std::string> names;
        for (size_t i = kHeaderWords; i < words.size() && words[i] >> 16 != 0; i += words[i] >> 16)
        {
            if ((words[i] & 0xffff) == kOpEntryPoint)
            {
                // The execution model and the function's id come before the name.
                names.emplace_back(reinterpret_cast<const char *>(&words[i + 3]));
            }
        }
        std::ranges::sort(names);
        return names;
    }

    // Whether spirv-val takes it as a module for Vulkan 1.1.
    bool isValidForVulkan11(const std::vector<std::byte> &spirv, const std::filesystem::path &scratch)
    {
        std::ofstream(scratch, std::ios::binary)
            .write(reinterpret_cast<const char *>(spirv.data()), static_cast<std::streamsize>(spirv.size()));
        std::string command = "\"" NGEN_TEST_SPIRV_VAL "\" --target-env vulkan1.1 \"" + scratch.string() + "\"";
#ifdef _WIN32
        // cmd takes off a command's outermost quotes.
        command = "\"" + command + "\"";
#endif
        return std::system(command.c_str()) == 0;
    }

    const SourceFile *findFile(const std::vector<SourceFile> &files, const std::filesystem::path &path)
    {
        const auto found = std::ranges::find(files, path, &SourceFile::path);
        return found != files.end() ? &*found : nullptr;
    }

    std::filesystem::path materialShader(const char *const name)
    {
        return std::filesystem::path(NGEN_TEST_MATERIAL_SHADER_DIRECTORY) / name;
    }

    std::filesystem::path lightingShader(const char *const name)
    {
        return std::filesystem::path(NGEN_TEST_LIGHTING_SHADER_DIRECTORY) / name;
    }

    std::string layoutChange(const std::string &name, const std::string &problem)
    {
        return "the parameter layout changed: '" + name + "' " + problem + "; build the game again to use it";
    }
} // namespace

// The same bytes say that the program is the one the build links, and that it was optimised as the build's is.
TEST_P(UneditedMaterialTest, CompilesToTheSpirvTheBuildMade)
{
    const MaterialFolder folder;
    const Compilation compiled = compiler().compile(GetParam().source, GetParam().layout);
    ASSERT_TRUE(compiled.spirv.has_value()) << compiled.spirv.error().message;
    EXPECT_EQ(entryPoints(*compiled.spirv), (std::vector<std::string>{"fragmentMain", "vertexMain"}));
    EXPECT_TRUE(isValidForVulkan11(*compiled.spirv, folder.file("compiled.spv")));
    EXPECT_TRUE(*compiled.spirv == builtSpirv(GetParam()));
}

INSTANTIATE_TEST_SUITE_P(Materials, UneditedMaterialTest,
                         ::testing::Values(kUnlitProbe, kUnlitTextured, kUnlitTextureOnly, kUnlitHelpers, kStandardProbe,
                                           kStandardPlain, kTestModel, kHelpedModel, kEveryKind, kValues, kNotAStruct,
                                           kMatrixRows),
                         [](const auto &test) { return std::string(test.param.name); });

TEST_F(MaterialCompilerTest, AVectorAfterAMatrixIsWhereTheBuildPlacesIt)
{
    ASSERT_EQ(kMatrixRows.layout.fields.size(), 2u);
    ASSERT_EQ(kMatrixRows.layout.fields[1], (NamedMaterialField{"after", {64, 16}}));
    const Compilation compiled = compiler().compile(kMatrixRows.source, kMatrixRows.layout);
    EXPECT_TRUE(compiled.spirv.has_value()) << compiled.spirv.error().message;
}

TEST_F(EditedMaterialTest, AMaterialNamedAsOneOfNgensModulesCompiles)
{
    std::filesystem::copy_file(folder.file("materials/standard_probe.slang"), folder.file("materials/mesh.slang"));
    const std::string path = folder.pathOf("materials/mesh.slang");
    const Compilation compiled = compiler().compile({path, {}}, kStandardProbe.layout);
    ASSERT_TRUE(compiled.spirv.has_value()) << compiled.spirv.error().message;
    EXPECT_TRUE(*compiled.spirv == builtSpirv(kStandardProbe));
}

TEST_F(EditedMaterialTest, AStaleCompiledModuleBesideAHelperIsNotUsed)
{
    folder.edit("materials/helpers/curve.slang", "value * value", "value * value * value");
    const Compilation alone = compile(kUnlitHelpers);
    ASSERT_TRUE(alone.spirv.has_value()) << alone.spirv.error().message;
    ASSERT_FALSE(*alone.spirv == builtSpirv(kUnlitHelpers));

    std::filesystem::copy_file(NGEN_TEST_STALE_MODULE_PATH, folder.file("materials/helpers/curve.slang-module"));
    const Compilation beside = compile(kUnlitHelpers);
    ASSERT_TRUE(beside.spirv.has_value()) << beside.spirv.error().message;
    EXPECT_TRUE(*beside.spirv == *alone.spirv);
}

TEST_F(EditedMaterialTest, EachCompileSeesAnEditMadeSinceTheLast)
{
    ASSERT_TRUE(compile(kUnlitProbe).spirv.has_value());
    folder.edit("materials/unlit_probe.slang", "pins.color = parameters", "pins.color = 0.5 * parameters");
    const Compilation edited = compile(kUnlitProbe);
    ASSERT_TRUE(edited.spirv.has_value()) << edited.spirv.error().message;
    EXPECT_FALSE(*edited.spirv == builtSpirv(kUnlitProbe));
}

TEST_F(EditedMaterialTest, AnEmptyHelperCompiles)
{
    folder.write("materials/helpers/nothing.slang", "");
    folder.edit("materials/unlit_helpers.slang", "import helpers.noise;", "import helpers.noise;\nimport helpers.nothing;");
    const Compilation compiled = compile(kUnlitHelpers);
    EXPECT_TRUE(compiled.spirv.has_value()) << compiled.spirv.error().message;
}

TEST_F(EditedMaterialTest, APathOutsideAsciiIsReadAndGivenBackAsUtf8)
{
    const std::filesystem::path name = std::filesystem::path(u8"mat\u00e9riaux") / u8"\u8272.slang";
    std::filesystem::create_directories(folder.file(name).parent_path() / "helpers");
    folder.write(name, folder.read("materials/unlit_helpers.slang"));
    for (const char *const helper : {"noise.slang", "curve.slang"})
    {
        std::filesystem::copy_file(folder.file("materials/helpers") / helper,
                                   folder.file(name).parent_path() / "helpers" / helper);
    }

    const std::string path = folder.pathOf(name);
    const Compilation compiled = compiler().compile({path, {}}, kUnlitHelpers.layout);
    ASSERT_TRUE(compiled.spirv.has_value()) << compiled.spirv.error().message;
    for (const std::filesystem::path &file :
         {folder.file(name), folder.file(name).parent_path() / "helpers" / "noise.slang"})
    {
        const SourceFile *const found = findFile(compiled.files, file);
        ASSERT_NE(found, nullptr);
        EXPECT_EQ(found->time, std::filesystem::last_write_time(file));
    }
}

TEST_F(EditedMaterialTest, AnEditThatChangesTheLayoutIsRefusedNamingTheFieldAndTheProblem)
{
    struct Case
    {
        const TestMaterial &material;
        const char *from;
        const char *to;
        const char *field;
        const char *problem;
    };
    constexpr const char *kNew = "is new";
    constexpr const char *kGone = "is gone";
    constexpr const char *kMoved = "has moved or changed type";
    constexpr const char *kOutside = "is outside the ParameterBlock at set 2";
    const std::vector<Case> cases{
        // Every field after an added one moves, and it is the added one that is named.
        {kUnlitTextured, "float4 tint;", "float4 extra;\n    float4 tint;", "extra", kNew},
        {kUnlitTextureOnly, "SamplerState baseSampler;", "SamplerState baseSampler;\n    float4 extra;", "extra", kNew},
        {kUnlitTextured, "Texture2D<float4> maskTexture;", "Texture2D<float4> more;\n    Texture2D<float4> maskTexture;",
         "more", kNew},
        {kUnlitProbeSwapped, "float4 variation;", "", "variation", kGone},
        {kEveryKind, "Texture1D<float4> line;", "", "line", kGone},
        {kPair, "float4 albedo;\n    float4 roughness;", "float4 roughness;\n    float4 albedo;", "roughness", kMoved},
        {kUnlitTextured, "SamplerState baseSampler;\n    Texture2D<float4> maskTexture;\n    SamplerState maskSampler;",
         "SamplerState maskSampler;\n    Texture2D<float4> maskTexture;\n    SamplerState baseSampler;", "maskSampler", kMoved},
        {kPair, "float4 roughness;", "float3 roughness;", "roughness", kMoved},
        {kEveryKind, "Texture2D<float4> flat;", "Texture3D<float4> flat;", "flat", kMoved},
        {kEveryKind, "Texture2D<float4> flat;", "Texture2DMS<float4> flat;", "flat", kMoved},
        {kEveryKind, "SamplerState smooth;", "Texture2D<float4> smooth;", "smooth", kMoved},
        {kEveryKind, "StructuredBuffer<float4> items;", "RWStructuredBuffer<float4> items;", "items", kMoved},
        {kEveryKind, "SamplerState samplers[2];", "SamplerState samplers[];", "samplers", kMoved},
        {kArray, "textures[2];", "textures[3];", "textures", kMoved},
        // A resource becomes a value.
        {kEveryKind, "ByteAddressBuffer bytes;", "float4 bytes;", "bytes", kMoved},
        {kUnlitProbe, "export struct", "Texture2D<float4> stray;\nexport struct", "stray", kOutside},
        {kUnlitProbe, "export struct", "[[vk::binding(0, 0)]] Texture2D<float4> stray;\nexport struct", "stray", kOutside},
        {kUnlitProbe, "export struct", "[[vk::binding(5, 2)]] Texture2D<float4> stray;\nexport struct", "stray", kOutside},
        {kUnlitProbe, "export struct", "uniform float4 stray;\nexport struct", "stray", kOutside},
        {kUnlitProbe, "export struct", "[[vk::constant_id(3)]] const bool stray = false;\nexport struct", "stray", kOutside},
        {kUnlitProbe, "export struct", "[[vk::binding(0, 3)]] ParameterBlock<Parameters> stray;\nexport struct", "stray", kOutside},
        {kUnlitProbe, "[[vk::binding(0, 2)]]", "[[vk::binding(0, 3)]]", "parameters", kOutside},
    };
    for (const Case &current : cases)
    {
        const std::string name = "materials/" + std::string(current.material.name) + ".slang";
        SCOPED_TRACE(name + ": " + current.to);
        const std::string before = folder.read(name);
        ASSERT_NO_FATAL_FAILURE(folder.edit(name, current.from, current.to));

        const Compilation compiled = compile(current.material);
        ASSERT_FALSE(compiled.spirv.has_value());
        EXPECT_EQ(compiled.spirv.error().code, ngen::ErrorCode::InvalidArgument);
        EXPECT_EQ(compiled.spirv.error().message, layoutChange(current.field, current.problem));
        EXPECT_NE(findFile(compiled.files, folder.file(name)), nullptr);
        EXPECT_NE(findFile(compiled.files, materialShader("unlit.slang")), nullptr);
        folder.write(name, before);
    }
}

TEST_F(MaterialCompilerTest, ABlockOfAnotherSizeThanExpectedIsRefusedNamingTheBlock)
{
    MaterialLayout expected = kUnlitProbe.layout;
    expected.parameterSize += 16;
    const Compilation compiled = compiler().compile(kUnlitProbe.source, expected);
    ASSERT_FALSE(compiled.spirv.has_value());
    EXPECT_EQ(compiled.spirv.error().message, layoutChange("parameters", "has moved or changed type"));
}

// The forward shader's names do not let a material's own parameter pass for one of them.
TEST_F(EditedMaterialTest, AParameterWithTheNameButNotThePlaceOfOneOfNgensIsRefused)
{
    MaterialSource source = kUnlitProbe.source;
    folder.write("materials/named.slang", "import shading;\nimport unlit;\n"
                                          "struct Block { float4 tint; }\n"
                                          "[[vk::binding(0, 1)]] ParameterBlock<Block> camera;\n"
                                          "struct Named : IUnlitMaterial\n{\n"
                                          "    UnlitPins evaluate(MaterialInput input)\n    {\n"
                                          "        UnlitPins pins;\n        pins.color = camera.tint.rgb;\n"
                                          "        pins.alpha = 1.0;\n        return pins;\n    }\n}\n"
                                          "export struct Material : IUnlitMaterial = Named;\n");
    const std::string path = folder.pathOf("materials/named.slang");
    source.material = path;
    const Compilation compiled = compiler().compile(source, {});
    ASSERT_FALSE(compiled.spirv.has_value());
    EXPECT_EQ(compiled.spirv.error().message, layoutChange("camera", "is outside the ParameterBlock at set 2"));
}

TEST_F(EditedMaterialTest, AnEditThatDoesNotCompileGivesSlangsMessageWithTheLine)
{
    folder.edit("materials/unlit_probe.slang", "UnlitPins pins;", "UnlitPins pins");
    const std::string text = folder.read("materials/unlit_probe.slang");
    // The token after the missing semicolon is on the next line.
    const auto line = 2 + std::count(text.begin(), text.begin() + static_cast<std::ptrdiff_t>(text.find("UnlitPins pins\n")),
                                     '\n');

    const Compilation compiled = compile(kUnlitProbe);
    ASSERT_FALSE(compiled.spirv.has_value());
    EXPECT_EQ(compiled.spirv.error().code, ngen::ErrorCode::InvalidArgument);
    EXPECT_TRUE(mentions(compiled.spirv.error(),
                         folder.pathOf("materials/unlit_probe.slang") + ":" + std::to_string(line) + ":"))
        << compiled.spirv.error().message;
    EXPECT_TRUE(mentions(compiled.spirv.error(), "unexpected")) << compiled.spirv.error().message;
}

// It loads, and fails only when its code is generated, which load does not go so far as to do.
TEST_F(EditedMaterialTest, AMaterialThatExportsNoMaterialLoadsButDoesNotCompile)
{
    const std::string path = folder.pathOf("materials/no_export.slang");
    const Loading loaded = compiler().load({path, {}});
    EXPECT_TRUE(loaded.result.has_value()) << loaded.result.error().message;
    const Compilation compiled = compiler().compile({path, {}}, {});
    ASSERT_FALSE(compiled.spirv.has_value());
    EXPECT_EQ(compiled.spirv.error().code, ngen::ErrorCode::InvalidArgument);
    EXPECT_TRUE(mentions(compiled.spirv.error(), "Material")) << compiled.spirv.error().message;
}

TEST_F(EditedMaterialTest, FilesAreEverythingAskedForOnceAndNoCompiledModule)
{
    folder.edit("materials/helped_model_material.slang", "import shading;", "import shading;\nimport helpers.noise;");
    const Compilation compiled = compile(kHelpedModel);
    ASSERT_TRUE(compiled.spirv.has_value()) << compiled.spirv.error().message;

    for (const std::filesystem::path &path :
         {folder.file("materials/helped_model_material.slang"), materialShader("forward.slang"),
          materialShader("mesh.slang"), materialShader("shading.slang"), lightingShader("lighting.slang"),
          folder.file("models/helped_model.slang"), folder.file("models/model_helpers/darken.slang"),
          folder.file("materials/helpers/noise.slang"), folder.file("materials/helpers/curve.slang")})
    {
        SCOPED_TRACE(path.string());
        const SourceFile *const found = findFile(compiled.files, path);
        ASSERT_NE(found, nullptr);
        EXPECT_EQ(found->time, std::filesystem::last_write_time(path));
    }
    // The model is looked for beside the material first, where it is not.
    const SourceFile *const missing = findFile(compiled.files, folder.file("materials/helped_model.slang"));
    ASSERT_NE(missing, nullptr);
    EXPECT_FALSE(missing->time.has_value());

    for (const SourceFile &file : compiled.files)
    {
        SCOPED_TRACE(file.path.string());
        EXPECT_NE(file.path.extension(), ".slang-module");
        EXPECT_EQ(std::ranges::count(compiled.files, file.path, &SourceFile::path), 1);
    }

    const Loading loaded = compiler().load(folder.source(kHelpedModel).view());
    ASSERT_TRUE(loaded.result.has_value()) << loaded.result.error().message;
    ASSERT_EQ(loaded.files.size(), compiled.files.size());
    for (size_t i = 0; i < loaded.files.size(); ++i)
    {
        EXPECT_EQ(loaded.files[i].path, compiled.files[i].path);
        EXPECT_EQ(loaded.files[i].time, compiled.files[i].time);
    }
}

TEST_F(EditedMaterialTest, AFailedCompileOrLoadGivesTheFilesItAskedFor)
{
    folder.edit("materials/unlit_helpers.slang", "import helpers.noise;", "import helpers.absent;");
    const Compilation compiled = compile(kUnlitHelpers);
    const Loading loaded = compiler().load(folder.source(kUnlitHelpers).view());
    ASSERT_FALSE(compiled.spirv.has_value());
    ASSERT_FALSE(loaded.result.has_value());
    EXPECT_EQ(loaded.result.error().message, compiled.spirv.error().message);
    EXPECT_TRUE(mentions(compiled.spirv.error(), "absent")) << compiled.spirv.error().message;
    for (const std::vector<SourceFile> *const files : {&compiled.files, &loaded.files})
    {
        const SourceFile *const absent = findFile(*files, folder.file("materials/helpers/absent.slang"));
        ASSERT_NE(absent, nullptr);
        EXPECT_FALSE(absent->time.has_value());
        const SourceFile *const material = findFile(*files, folder.file("materials/unlit_helpers.slang"));
        ASSERT_NE(material, nullptr);
        EXPECT_TRUE(material->time.has_value());
    }
}

// A header's paths are relative: the files are read, and recorded, by the whole path from the project's root.
TEST_F(MaterialCompilerTest, ARelativeSourceIsReadFromTheProjectsRoot)
{
    ASSERT_TRUE(std::filesystem::path(kTestModel.source.material).is_relative());
    ASSERT_TRUE(std::filesystem::path(kTestModel.source.model).is_relative());
    const Loading loaded = compiler().load(kTestModel.source);
    ASSERT_TRUE(loaded.result.has_value()) << loaded.result.error().message;
    const std::filesystem::path shaders = NGEN_TEST_SHADER_DIRECTORY;
    for (const std::filesystem::path &path :
         {shaders / "materials/test_model_material.slang", shaders / "models/test_model.slang"})
    {
        SCOPED_TRACE(path.string());
        const SourceFile *const found = findFile(loaded.files, path);
        ASSERT_NE(found, nullptr);
        EXPECT_TRUE(found->time.has_value());
    }
}

TEST_F(EditedMaterialTest, AMaterialWithNoFileFailsNamingItAndGivesBothSources)
{
    const std::string path = folder.pathOf("materials/absent.slang");
    const Loading loaded = compiler().load({path, {}});
    ASSERT_FALSE(loaded.result.has_value());
    EXPECT_EQ(loaded.result.error().code, ngen::ErrorCode::InvalidArgument);
    EXPECT_TRUE(mentions(loaded.result.error(), path)) << loaded.result.error().message;
    const SourceFile *const material = findFile(loaded.files, folder.file("materials/absent.slang"));
    ASSERT_NE(material, nullptr);
    EXPECT_FALSE(material->time.has_value());
    EXPECT_NE(findFile(loaded.files, materialShader("forward.slang")), nullptr);
}

TEST(ModificationTime, OnlyAFileHasOne)
{
    const MaterialFolder folder;
    EXPECT_EQ(modificationTime(folder.file("materials/unlit_probe.slang")),
              std::filesystem::last_write_time(folder.file("materials/unlit_probe.slang")));
    EXPECT_FALSE(modificationTime(folder.file("materials")).has_value());
    EXPECT_FALSE(modificationTime(folder.file("materials/absent.slang")).has_value());
}
