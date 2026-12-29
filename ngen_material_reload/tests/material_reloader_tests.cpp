// Spec: material-reload. Behaviour changes go through it.
#include <ngen/renderer/material_reloader.h>

#include "allocation_counter.h"
#include "error_mentions.h"
#include "material_folder.h"
#include "material_test_fixture.h"

#include <gtest/gtest.h>

#include <chrono>
#include <cstddef>
#include <cstdio>
#include <deque>
#include <filesystem>
#include <fstream>
#include <optional>
#include <string>
#include <system_error>
#include <utility>
#include <vector>

#ifdef _WIN32
#include <share.h>
#else
#include <unistd.h>
#endif

using namespace ngen::renderer;
using namespace ngen::renderer::tests;
using namespace ngen::rhi;

namespace
{
    // While it lives the file is there, with its modification time, and cannot be opened to be read. Root still can.
    class UnreadableFile
    {
    public:
        explicit UnreadableFile(std::filesystem::path path) : path_(std::move(path))
        {
#ifdef _WIN32
            held_ = _wfsopen(path_.c_str(), L"rb", _SH_DENYRW);
#else
            std::filesystem::permissions(path_, std::filesystem::perms::none);
#endif
            EXPECT_TRUE(std::filesystem::is_regular_file(path_));
            EXPECT_FALSE(std::ifstream(path_, std::ios::binary).is_open());
        }

        ~UnreadableFile()
        {
#ifdef _WIN32
            if (held_ != nullptr)
            {
                std::fclose(held_);
            }
#else
            std::error_code ignored;
            std::filesystem::permissions(
                path_, std::filesystem::perms::owner_read | std::filesystem::perms::owner_write, ignored);
#endif
        }

        UnreadableFile(const UnreadableFile &) = delete;
        UnreadableFile &operator=(const UnreadableFile &) = delete;

    private:
        std::filesystem::path path_;
#ifdef _WIN32
        std::FILE *held_ = nullptr;
#endif
    };

    // While it lives the working directory is `folder`.
    class WorkingDirectory
    {
    public:
        explicit WorkingDirectory(const std::filesystem::path &folder) : before_(std::filesystem::current_path())
        {
            std::filesystem::current_path(folder);
        }

        ~WorkingDirectory()
        {
            std::error_code ignored;
            std::filesystem::current_path(before_, ignored);
        }

        WorkingDirectory(const WorkingDirectory &) = delete;
        WorkingDirectory &operator=(const WorkingDirectory &) = delete;

    private:
        std::filesystem::path before_;
    };

    // Each material is created from the build's SPIR-V, so that each has a shader of its own. The reloader is given the
    // test's copy of its source: by watch for one that makeWatched makes, and through the store for one of makeBuilt's.
    class MaterialReloaderTest : public MaterialStoreTest
    {
    protected:
        void SetUp() override
        {
            auto created = MaterialReloader::create();
            ASSERT_TRUE(created.has_value()) << created.error().message;
            reloader_.emplace(std::move(*created));
        }

        [[nodiscard]] MaterialReloader &reloader()
        {
            return *reloader_;
        }

        // A material made from the SPIR-V the build made, naming that build when one is given. Its block holds no
        // resources.
        [[nodiscard]] MaterialHandle make(const TestMaterial &material, const MaterialBuild &build = {})
        {
            EXPECT_TRUE(material.layout.resources.empty());
            const std::vector<std::byte> spirv = builtSpirv(material);
            MaterialDescription description;
            description.spirv = spirv;
            description.build = build;
            description.parameters = counting(material.layout.parameterSize);
            const auto created = store.create(description);
            EXPECT_TRUE(created.has_value()) << (created.has_value() ? "" : created.error().message);
            return created.value_or(MaterialHandle{});
        }

        // Watches the material with the folder's copy of its source.
        void watch(const MaterialHandle handle, const TestMaterial &material)
        {
            const auto watched = reloader().watch(handle, folder.source(material).view(), material.layout);
            ASSERT_TRUE(watched.has_value()) << watched.error().message;
        }

        // Makes a material and watches it.
        [[nodiscard]] MaterialHandle makeWatched(const TestMaterial &material)
        {
            const MaterialHandle handle = make(material);
            watch(handle, material);
            return handle;
        }

        // Makes a material whose build is the folder's copy of its source, for update to find.
        [[nodiscard]] MaterialHandle makeBuilt(const TestMaterial &material)
        {
            sources_.push_back(folder.source(material));
            return make(material, {sources_.back().view(), material.layout});
        }

        // Makes an instance of a material that make made.
        [[nodiscard]] MaterialHandle makeInstance(const MaterialHandle base, const TestMaterial &material)
        {
            const auto created = store.createInstance(base, {counting(material.layout.parameterSize), {}});
            EXPECT_TRUE(created.has_value()) << (created.has_value() ? "" : created.error().message);
            return created.value_or(MaterialHandle{});
        }

        [[nodiscard]] std::vector<MaterialReload> updateAt(const int milliseconds)
        {
            return reloader().update(store,
                                     std::chrono::steady_clock::time_point{} + std::chrono::milliseconds(milliseconds));
        }

        // The update at that time returned one entry, for that material, with no error.
        void expectReloadAt(const int milliseconds, const TestMaterial &material)
        {
            const std::vector<MaterialReload> reloads = updateAt(milliseconds);
            ASSERT_EQ(reloads.size(), 1u);
            EXPECT_EQ(reloads[0].material, folder.source(material).material);
            EXPECT_TRUE(reloads[0].result.has_value()) << reloads[0].result.error().message;
        }

        // The update at that time returned one entry, for that material, with an error, which it gives.
        [[nodiscard]] ngen::Error failureAt(const int milliseconds, const TestMaterial &material)
        {
            const std::vector<MaterialReload> reloads = updateAt(milliseconds);
            if (reloads.size() != 1 || reloads[0].result.has_value())
            {
                ADD_FAILURE() << "at " << milliseconds << " ms there is not one entry that failed, but "
                              << reloads.size() << " entries";
                return {ngen::ErrorCode::Internal, "no failure"};
            }
            const std::string path = folder.source(material).material;
            EXPECT_EQ(reloads[0].material, path);
            EXPECT_TRUE(reloads[0].result.error().message.starts_with("update: " + path + ": "))
                << reloads[0].result.error().message;
            return reloads[0].result.error();
        }

        void expectNothingAt(const int milliseconds)
        {
            const std::vector<MaterialReload> reloads = updateAt(milliseconds);
            EXPECT_TRUE(reloads.empty()) << "at " << milliseconds << " ms there is an entry for " << reloads[0].material
                                         << (reloads[0].result ? "" : ": " + reloads[0].result.error().message);
        }

        [[nodiscard]] PipelineHandle pipelineOf(const MaterialHandle material) const
        {
            const MaterialBinding *const binding = store.find(material);
            return binding != nullptr ? binding->pipeline : PipelineHandle{};
        }

        // Halves the colour kUnlitProbe draws.
        void editProbe()
        {
            folder.edit("materials/unlit_probe.slang", "pins.color = parameters", "pins.color = 0.5 * parameters");
        }

        MaterialFolder folder;
        MaterialStore store = makeStore();

    private:
        // What the builds of the store's materials view, in a container that leaves its elements where they are.
        std::deque<CopiedSource> sources_;
        std::optional<MaterialReloader> reloader_;
    };
} // namespace

TEST_F(MaterialReloaderTest, AnUneditedSourceIsNeitherReloadedNorCreatesAnything)
{
    const MaterialHandle material = makeWatched(kUnlitProbe);
    const PipelineHandle pipeline = pipelineOf(material);
    const LiveCounts before = live();
    expectNothingAt(0);
    expectNothingAt(250);
    expectNothingAt(500);
    EXPECT_EQ(live(), before);
    EXPECT_EQ(forwarding.createdPipelines.size(), 1u);
    EXPECT_EQ(pipelineOf(material), pipeline);
}

TEST_F(MaterialReloaderTest, AnEditIsReloadedOnceItHasSettledBehindTheSameHandle)
{
    const MaterialHandle material = makeWatched(kUnlitProbe);
    const MaterialBinding before = *store.find(material);
    expectNothingAt(0);
    ASSERT_NO_FATAL_FAILURE(editProbe());
    expectNothingAt(100);
    expectNothingAt(250);
    EXPECT_EQ(pipelineOf(material), before.pipeline);
    expectReloadAt(500, kUnlitProbe);
    ASSERT_NE(store.find(material), nullptr);
    EXPECT_NE(pipelineOf(material), before.pipeline);
    EXPECT_FALSE(pipelineOf(material).isNull());
    EXPECT_EQ(store.find(material)->group, before.group);
    expectNothingAt(750);
}

TEST_F(MaterialReloaderTest, ACheckIsMadeOnlyWhen250MillisecondsHavePassedSinceTheLast)
{
    static_cast<void>(makeWatched(kUnlitProbe));
    expectNothingAt(100);
    ASSERT_NO_FATAL_FAILURE(editProbe());
    // The edit is first seen at 350 ms, so it settles at 600 and not before.
    expectNothingAt(349);
    expectNothingAt(350);
    expectNothingAt(599);
    expectReloadAt(600, kUnlitProbe);
}

TEST_F(MaterialReloaderTest, AFileStillBeingWrittenIsNotReloadedUntilItsTimeSettles)
{
    static_cast<void>(makeWatched(kUnlitProbe));
    expectNothingAt(0);
    ASSERT_NO_FATAL_FAILURE(editProbe());
    expectNothingAt(250);
    folder.touch("materials/unlit_probe.slang");
    expectNothingAt(500);
    expectReloadAt(750, kUnlitProbe);
}

TEST_F(MaterialReloaderTest, AMaterialWaitsForEveryChangedFileToSettle)
{
    static_cast<void>(makeWatched(kUnlitHelpers));
    expectNothingAt(0);
    folder.edit("materials/unlit_helpers.slang", "float3(input.uv0, 0.5)", "float3(input.uv0, 0.25)");
    folder.edit("materials/helpers/noise.slang", "return curve(value);", "return curve(value) * 0.5;");
    expectNothingAt(250);
    folder.touch("materials/helpers/noise.slang");
    expectNothingAt(500);
    expectReloadAt(750, kUnlitHelpers);
    expectNothingAt(1000);
}

TEST_F(MaterialReloaderTest, AnEditToAHelpersHelperAModelOrAModelsHelperReloadsTheMaterialsThatUseIt)
{
    const MaterialHandle helpers = makeWatched(kUnlitHelpers);
    const MaterialHandle model = makeWatched(kTestModel);
    const MaterialHandle helped = makeWatched(kHelpedModel);
    const auto pipelines = [&] { return std::vector{pipelineOf(helpers), pipelineOf(model), pipelineOf(helped)}; };
    expectNothingAt(0);

    std::vector<PipelineHandle> before = pipelines();
    folder.edit("materials/helpers/curve.slang", "value * value", "value * 0.5");
    expectNothingAt(250);
    expectReloadAt(500, kUnlitHelpers);
    EXPECT_NE(pipelineOf(helpers), before[0]);

    before = pipelines();
    folder.edit("models/test_model.slang", "0.75 + 0.25", "0.5 + 0.5");
    expectNothingAt(750);
    expectReloadAt(1000, kTestModel);
    EXPECT_NE(pipelineOf(model), before[1]);

    before = pipelines();
    folder.edit("models/model_helpers/darken.slang", "0.75 + 0.25", "0.5 + 0.5");
    expectNothingAt(1250);
    expectReloadAt(1500, kHelpedModel);
    EXPECT_EQ(pipelineOf(helpers), before[0]);
    EXPECT_EQ(pipelineOf(model), before[1]);
    EXPECT_NE(pipelineOf(helped), before[2]);
}

TEST_F(MaterialReloaderTest, AnEditThatDoesNotCompileIsReportedOnceAndTheOldLookStaysUntilItIsMended)
{
    const MaterialHandle material = makeWatched(kUnlitProbe);
    const PipelineHandle pipeline = pipelineOf(material);
    expectNothingAt(0);
    folder.edit("materials/unlit_probe.slang", "UnlitPins pins;", "UnlitPins pins");
    expectNothingAt(250);
    const ngen::Error error = failureAt(500, kUnlitProbe);
    EXPECT_EQ(error.code, ngen::ErrorCode::InvalidArgument);
    // Slang names the token after the missing semicolon, which begins line 22.
    EXPECT_TRUE(mentions(error, folder.pathOf("materials/unlit_probe.slang") + ":22:")) << error.message;
    EXPECT_TRUE(mentions(error, "unexpected")) << error.message;
    EXPECT_EQ(pipelineOf(material), pipeline);
    EXPECT_EQ(forwarding.createdPipelines.size(), 1u);
    expectNothingAt(750);
    expectNothingAt(1000);

    folder.edit("materials/unlit_probe.slang", "UnlitPins pins\n", "UnlitPins pins;\n");
    expectNothingAt(1250);
    expectReloadAt(1500, kUnlitProbe);
    EXPECT_NE(pipelineOf(material), pipeline);
}

TEST_F(MaterialReloaderTest, AnEditThatChangesTheLayoutIsReportedAndTheOldLookStays)
{
    const MaterialHandle material = makeWatched(kUnlitProbe);
    const PipelineHandle pipeline = pipelineOf(material);
    expectNothingAt(0);
    folder.edit("materials/unlit_probe.slang", "    float4 variation;", "    float4 variation;\n    float4 extra;");
    expectNothingAt(250);
    const ngen::Error error = failureAt(500, kUnlitProbe);
    EXPECT_EQ(error.code, ngen::ErrorCode::InvalidArgument);
    EXPECT_TRUE(mentions(error, "'extra' is new")) << error.message;
    EXPECT_EQ(pipelineOf(material), pipeline);
    EXPECT_EQ(forwarding.createdPipelines.size(), 1u);
    expectNothingAt(750);
}

TEST_F(MaterialReloaderTest, CreatingAMissingImportAndMendingABrokenOneReload)
{
    static_cast<void>(makeWatched(kUnlitHelpers));
    expectNothingAt(0);
    folder.edit("materials/unlit_helpers.slang", "import helpers.noise;",
                "import helpers.noise;\nimport helpers.added;");
    expectNothingAt(250);
    EXPECT_TRUE(mentions(failureAt(500, kUnlitHelpers), "added"));
    expectNothingAt(750);

    folder.write("materials/helpers/added.slang", "module added;\npublic float added() { return 1.0 }\n");
    expectNothingAt(1000);
    EXPECT_TRUE(mentions(failureAt(1250, kUnlitHelpers), folder.pathOf("materials/helpers/added.slang") + ":2:"));
    expectNothingAt(1500);

    folder.edit("materials/helpers/added.slang", "1.0 }", "1.0; }");
    expectNothingAt(1750);
    expectReloadAt(2000, kUnlitHelpers);
}

// The broken material no longer imports its helper, so Slang does not ask for it.
TEST_F(MaterialReloaderTest, AfterAFailureAFileOnlyTheCompileBeforeItAskedForIsStillWatched)
{
    static_cast<void>(makeWatched(kUnlitHelpers));
    expectNothingAt(0);
    folder.edit("materials/unlit_helpers.slang", "import helpers.noise;", "");
    expectNothingAt(250);
    EXPECT_TRUE(mentions(failureAt(500, kUnlitHelpers), "shaped"));
    expectNothingAt(750);

    folder.touch("materials/helpers/curve.slang");
    expectNothingAt(1000);
    EXPECT_TRUE(mentions(failureAt(1250, kUnlitHelpers), "shaped"));
    expectNothingAt(1500);
}

TEST_F(MaterialReloaderTest, EveryMaterialOfASourceIsReplacedByOneEntryAndAnotherSourcesIsNot)
{
    const MaterialHandle first = makeWatched(kUnlitProbe);
    const MaterialHandle second = makeWatched(kUnlitProbe);
    const MaterialHandle other = makeWatched(kPair);
    const PipelineHandle firstBefore = pipelineOf(first);
    const PipelineHandle secondBefore = pipelineOf(second);
    const PipelineHandle otherBefore = pipelineOf(other);
    expectNothingAt(0);
    ASSERT_NO_FATAL_FAILURE(editProbe());
    expectNothingAt(250);
    expectReloadAt(500, kUnlitProbe);
    EXPECT_NE(pipelineOf(first), firstBefore);
    EXPECT_NE(pipelineOf(second), secondBefore);
    EXPECT_NE(pipelineOf(first), pipelineOf(second));
    EXPECT_EQ(pipelineOf(other), otherBefore);
}

TEST_F(MaterialReloaderTest, EntriesAreInTheOrderTheirSourcesWereFirstWatched)
{
    const MaterialHandle pair = makeWatched(kPair);
    static_cast<void>(makeWatched(kUnlitProbe));
    store.destroy(pair);
    static_cast<void>(makeWatched(kPair));
    expectNothingAt(0);
    ASSERT_NO_FATAL_FAILURE(editProbe());
    folder.edit("materials/layout_pair.slang", "pins.alpha = 1.0;", "pins.alpha = 0.5;");
    expectNothingAt(250);
    const std::vector<MaterialReload> reloads = updateAt(500);
    ASSERT_EQ(reloads.size(), 2u);
    EXPECT_EQ(reloads[0].material, folder.source(kPair).material);
    EXPECT_EQ(reloads[1].material, folder.source(kUnlitProbe).material);
}

// A game built from an older source than the file's expects another layout of it, so its material is another entry.
TEST_F(MaterialReloaderTest, ASourceWatchedWithTwoLayoutsHasAnEntryForEach)
{
    const MaterialHandle current = makeWatched(kUnlitProbe);
    const MaterialHandle older = make(kPair);
    ASSERT_TRUE(reloader().watch(older, folder.source(kUnlitProbe).view(), kPair.layout).has_value());
    const PipelineHandle currentBefore = pipelineOf(current);
    const PipelineHandle olderBefore = pipelineOf(older);
    expectNothingAt(0);
    ASSERT_NO_FATAL_FAILURE(editProbe());
    expectNothingAt(250);
    const std::vector<MaterialReload> reloads = updateAt(500);
    ASSERT_EQ(reloads.size(), 2u);
    EXPECT_TRUE(reloads[0].result.has_value());
    ASSERT_FALSE(reloads[1].result.has_value());
    EXPECT_TRUE(mentions(reloads[1].result.error(), "the parameter layout changed"));
    EXPECT_NE(pipelineOf(current), currentBefore);
    EXPECT_EQ(pipelineOf(older), olderBefore);
}

TEST_F(MaterialReloaderTest, WatchCopiesTheSourceAndTheLayout)
{
    const MaterialHandle material = make(kUnlitProbe);
    {
        CopiedSource source = folder.source(kUnlitProbe);
        std::vector<std::string> names;
        for (const NamedMaterialField &field : kUnlitProbe.layout.fields)
        {
            names.emplace_back(field.name);
        }
        std::vector<NamedMaterialField> fields(kUnlitProbe.layout.fields.begin(), kUnlitProbe.layout.fields.end());
        for (size_t i = 0; i < fields.size(); ++i)
        {
            fields[i].name = names[i];
        }
        ASSERT_TRUE(
            reloader().watch(material, source.view(), {kUnlitProbe.layout.parameterSize, fields, {}}).has_value());
        source.material.assign(source.material.size(), '?');
        names.assign(names.size(), "?");
        fields.assign(fields.size(), {});
    }
    // A second source, for which the first may be moved.
    static_cast<void>(makeWatched(kPair));
    expectNothingAt(0);
    ASSERT_NO_FATAL_FAILURE(editProbe());
    expectNothingAt(250);
    expectReloadAt(500, kUnlitProbe);
}

TEST_F(MaterialReloaderTest, WatchingAHandleAgainReplacesWhatItWasWatchedWith)
{
    const MaterialHandle material = makeWatched(kPair);
    watch(material, kUnlitProbe);
    expectNothingAt(0);
    folder.edit("materials/layout_pair.slang", "pins.alpha = 1.0;", "pins.alpha = 0.5;");
    expectNothingAt(250);
    expectNothingAt(500);
    ASSERT_NO_FATAL_FAILURE(editProbe());
    expectNothingAt(750);
    expectReloadAt(1000, kUnlitProbe);
}

TEST_F(MaterialReloaderTest, ADestroyedMaterialIsForgottenAndTheOthersAreStillReloaded)
{
    const MaterialHandle first = makeWatched(kUnlitProbe);
    const MaterialHandle second = makeWatched(kUnlitProbe);
    expectNothingAt(0);
    store.destroy(first);
    const PipelineHandle before = pipelineOf(second);
    ASSERT_NO_FATAL_FAILURE(editProbe());
    expectNothingAt(250);
    expectReloadAt(500, kUnlitProbe);
    EXPECT_NE(pipelineOf(second), before);
}

TEST_F(MaterialReloaderTest, ASourceWithNoMaterialLeftWaitsForOneAndRemembersItsFiles)
{
    const MaterialHandle first = makeWatched(kUnlitProbe);
    const MaterialHandle second = makeWatched(kUnlitProbe);
    expectNothingAt(0);
    store.destroy(first);
    store.destroy(second);
    ASSERT_NO_FATAL_FAILURE(editProbe());
    expectNothingAt(250);
    expectNothingAt(500);
    expectNothingAt(750);

    // The edit was made before it was watched, and since the source was.
    const MaterialHandle third = makeWatched(kUnlitProbe);
    const PipelineHandle before = pipelineOf(third);
    expectNothingAt(1000);
    expectReloadAt(1250, kUnlitProbe);
    EXPECT_NE(pipelineOf(third), before);
}

TEST_F(MaterialReloaderTest, AMaterialWatchedAfterItsSourceWasReloadedCatchesUpAtTheNextCheck)
{
    const MaterialHandle first = makeWatched(kUnlitProbe);
    expectNothingAt(0);
    ASSERT_NO_FATAL_FAILURE(editProbe());
    expectNothingAt(250);
    expectReloadAt(500, kUnlitProbe);

    const MaterialHandle second = makeWatched(kUnlitProbe);
    const PipelineHandle firstBefore = pipelineOf(first);
    const PipelineHandle secondBefore = pipelineOf(second);
    expectNothingAt(749);
    expectReloadAt(750, kUnlitProbe);
    EXPECT_NE(pipelineOf(second), secondBefore);
    EXPECT_NE(pipelineOf(first), firstBefore);
    expectNothingAt(1000);
}

TEST_F(MaterialReloaderTest, AMaterialWatchedBeforeAnyReloadWaitsForAnEdit)
{
    static_cast<void>(makeWatched(kUnlitProbe));
    expectNothingAt(0);
    const MaterialHandle second = makeWatched(kUnlitProbe);
    const PipelineHandle before = pipelineOf(second);
    expectNothingAt(250);
    expectNothingAt(500);
    EXPECT_EQ(pipelineOf(second), before);
}

TEST_F(MaterialReloaderTest, ASourceDueForANewMaterialStillWaitsForAChangedFileToSettle)
{
    static_cast<void>(makeWatched(kUnlitProbe));
    expectNothingAt(0);
    ASSERT_NO_FATAL_FAILURE(editProbe());
    expectNothingAt(250);
    expectReloadAt(500, kUnlitProbe);

    static_cast<void>(makeWatched(kUnlitProbe));
    folder.touch("materials/unlit_probe.slang");
    expectNothingAt(750);
    expectReloadAt(1000, kUnlitProbe);
    expectNothingAt(1250);
}

TEST_F(MaterialReloaderTest, ANewMaterialMakesAReloadedSourceThatHasSinceFailedDueAgain)
{
    static_cast<void>(makeWatched(kUnlitProbe));
    expectNothingAt(0);
    ASSERT_NO_FATAL_FAILURE(editProbe());
    expectNothingAt(250);
    expectReloadAt(500, kUnlitProbe);
    folder.edit("materials/unlit_probe.slang", "UnlitPins pins;", "UnlitPins pins");
    expectNothingAt(750);
    static_cast<void>(failureAt(1000, kUnlitProbe));
    expectNothingAt(1250);

    static_cast<void>(makeWatched(kUnlitProbe));
    static_cast<void>(failureAt(1500, kUnlitProbe));
    expectNothingAt(1750);
}

TEST_F(MaterialReloaderTest, AMaterialWhosePipelineCannotBeMadeKeepsItsOwnAndTheEntryHoldsTheDevicesError)
{
    const MaterialHandle material = makeWatched(kUnlitProbe);
    const PipelineHandle pipeline = pipelineOf(material);
    expectNothingAt(0);
    ASSERT_NO_FATAL_FAILURE(editProbe());
    expectNothingAt(250);
    forwarding.failCreatePipeline = true;
    const ngen::Error error = failureAt(500, kUnlitProbe);
    EXPECT_EQ(error.code, ngen::ErrorCode::DeviceLost);
    EXPECT_TRUE(mentions(error, "createPipeline failed for the test")) << error.message;
    EXPECT_EQ(pipelineOf(material), pipeline);
    // It is not tried again until a file changes.
    forwarding.failCreatePipeline = false;
    expectNothingAt(750);
    expectNothingAt(1000);
}

TEST_F(MaterialReloaderTest, WhenTheFirstOfTwoMaterialsCannotBeReplacedTheSecondIs)
{
    const MaterialHandle first = makeWatched(kUnlitProbe);
    const MaterialHandle second = makeWatched(kUnlitProbe);
    const PipelineHandle firstBefore = pipelineOf(first);
    const PipelineHandle secondBefore = pipelineOf(second);
    expectNothingAt(0);
    ASSERT_NO_FATAL_FAILURE(editProbe());
    expectNothingAt(250);
    forwarding.pipelineCallsToFail = 1;
    const ngen::Error error = failureAt(500, kUnlitProbe);
    EXPECT_EQ(error.code, ngen::ErrorCode::DeviceLost);
    EXPECT_TRUE(mentions(error, "createPipeline failed for one of pipelineCallsToFail")) << error.message;
    EXPECT_EQ(pipelineOf(first), firstBefore);
    EXPECT_NE(pipelineOf(second), secondBefore);
    EXPECT_FALSE(pipelineOf(second).isNull());
}

TEST_F(MaterialReloaderTest, WhenTwoMaterialsFailDifferentlyTheEntryHoldsTheFirstsError)
{
    const MaterialHandle first = makeWatched(kUnlitProbe);
    const MaterialHandle second = makeWatched(kUnlitProbe);
    const PipelineHandle firstBefore = pipelineOf(first);
    const PipelineHandle secondBefore = pipelineOf(second);
    expectNothingAt(0);
    ASSERT_NO_FATAL_FAILURE(editProbe());
    expectNothingAt(250);
    // The first call fails with the one's message, and the second with the other's.
    forwarding.pipelineCallsToFail = 1;
    forwarding.failCreatePipeline = true;
    const ngen::Error error = failureAt(500, kUnlitProbe);
    EXPECT_TRUE(mentions(error, "createPipeline failed for one of pipelineCallsToFail")) << error.message;
    EXPECT_EQ(forwarding.pipelineCallsToFail, 0u);
    EXPECT_EQ(pipelineOf(first), firstBefore);
    EXPECT_EQ(pipelineOf(second), secondBefore);
}

// As an editor or a virus scanner may leave it for a while.
TEST_F(MaterialReloaderTest, AFileThatCannotBeOpenedFailsOnceAndIsReloadedWhenItCanBe)
{
#ifndef _WIN32
    if (geteuid() == 0)
    {
        GTEST_SKIP() << "root can open any file";
    }
#endif
    const MaterialHandle material = makeWatched(kUnlitProbe);
    const PipelineHandle pipeline = pipelineOf(material);
    expectNothingAt(0);
    ASSERT_NO_FATAL_FAILURE(editProbe());
    expectNothingAt(250);
    {
        const UnreadableFile locked(folder.file("materials/unlit_probe.slang"));
        // It had a time at the check before and has none now, so it has not settled.
        expectNothingAt(500);
        const ngen::Error error = failureAt(750, kUnlitProbe);
        EXPECT_EQ(error.code, ngen::ErrorCode::InvalidArgument);
        EXPECT_TRUE(mentions(error, "cannot read '" + folder.pathOf("materials/unlit_probe.slang") + "'"))
            << error.message;
        expectNothingAt(1000);
        expectNothingAt(1250);
        EXPECT_EQ(pipelineOf(material), pipeline);
    }
    expectNothingAt(1500);
    expectReloadAt(1750, kUnlitProbe);
    EXPECT_NE(pipelineOf(material), pipeline);
}

TEST_F(MaterialReloaderTest, ASourceThatDoesNotLoadWhenWatchedIsReportedByTheFirstUpdateOnce)
{
    folder.edit("materials/unlit_probe.slang", "UnlitPins pins;", "UnlitPins pins");
    const MaterialHandle material = makeWatched(kUnlitProbe);
    const PipelineHandle pipeline = pipelineOf(material);
    const ngen::Error error = failureAt(0, kUnlitProbe);
    EXPECT_EQ(error.code, ngen::ErrorCode::InvalidArgument);
    EXPECT_TRUE(mentions(error, "unexpected")) << error.message;
    EXPECT_EQ(pipelineOf(material), pipeline);
    expectNothingAt(250);
    expectNothingAt(500);

    folder.edit("materials/unlit_probe.slang", "UnlitPins pins\n", "UnlitPins pins;\n");
    expectNothingAt(750);
    expectReloadAt(1000, kUnlitProbe);
}

TEST_F(MaterialReloaderTest, AHeadersOwnSourceIsFoundWhateverTheWorkingDirectory)
{
    const WorkingDirectory elsewhere(folder.file("materials"));
    ASSERT_FALSE(std::filesystem::equivalent(std::filesystem::current_path(), NGEN_TEST_PROJECT_ROOT));
    // One of a game's model too, so that the model's path is found as well as the material's.
    for (const TestMaterial &material : {kUnlitProbe, kTestModel})
    {
        ASSERT_TRUE(reloader().watch(make(material), material.source, material.layout).has_value());
    }
    expectNothingAt(0);
}

TEST_F(MaterialReloaderTest, AnEntryAndItsMessageGiveARelativePathAsTheSourceDid)
{
    const std::string path = "absent/material.slang";
    ASSERT_TRUE(reloader().watch(make(kUnlitProbe), {path, {}}, kUnlitProbe.layout).has_value());
    const std::vector<MaterialReload> reloads = updateAt(0);
    ASSERT_EQ(reloads.size(), 1u);
    EXPECT_EQ(reloads[0].material, path);
    ASSERT_FALSE(reloads[0].result.has_value());
    EXPECT_EQ(reloads[0].result.error().message, "update: " + path + ": cannot read '" + path + "'");
}

TEST_F(MaterialReloaderTest, AMaterialCreatedWithABuildIsReloadedByAnEditWithNoCallOfWatch)
{
    const MaterialHandle found = makeBuilt(kUnlitProbe);
    const MaterialHandle unnamed = make(kUnlitProbe);
    const PipelineHandle foundBefore = pipelineOf(found);
    const PipelineHandle unnamedBefore = pipelineOf(unnamed);
    expectNothingAt(0);
    expectNothingAt(250);
    EXPECT_EQ(forwarding.createdPipelines.size(), 2u);

    ASSERT_NO_FATAL_FAILURE(editProbe());
    expectNothingAt(500);
    expectReloadAt(750, kUnlitProbe);
    EXPECT_NE(pipelineOf(found), foundBefore);
    // One created without a build is not known to be of that source.
    EXPECT_EQ(pipelineOf(unnamed), unnamedBefore);
    // The store still names the material, which is not watched again: that would make its reloaded source due.
    expectNothingAt(1000);
    expectNothingAt(1250);
}

TEST_F(MaterialReloaderTest, AMaterialCreatedAfterTheFirstUpdateIsFoundAndReloadedByAnEdit)
{
    expectNothingAt(0);
    const MaterialHandle material = makeBuilt(kUnlitProbe);
    const PipelineHandle before = pipelineOf(material);
    expectNothingAt(250);
    ASSERT_NO_FATAL_FAILURE(editProbe());
    expectNothingAt(500);
    expectReloadAt(750, kUnlitProbe);
    EXPECT_NE(pipelineOf(material), before);
}

TEST_F(MaterialReloaderTest, MaterialsFoundWithOneBuildShareAnEntry)
{
    const MaterialHandle first = makeBuilt(kUnlitProbe);
    const MaterialHandle second = makeBuilt(kUnlitProbe);
    const PipelineHandle firstBefore = pipelineOf(first);
    const PipelineHandle secondBefore = pipelineOf(second);
    expectNothingAt(0);
    ASSERT_NO_FATAL_FAILURE(editProbe());
    expectNothingAt(250);
    expectReloadAt(500, kUnlitProbe);
    EXPECT_NE(pipelineOf(first), firstBefore);
    EXPECT_NE(pipelineOf(second), secondBefore);
}

TEST_F(MaterialReloaderTest, AnInstanceWhoseBaseIsDestroyedAfterItIsStillReloadedByAnEdit)
{
    const MaterialHandle base = makeBuilt(kUnlitProbe);
    const MaterialHandle instance = makeInstance(base, kUnlitProbe);
    const PipelineHandle before = pipelineOf(instance);
    expectNothingAt(0);
    store.destroy(base);
    ASSERT_NO_FATAL_FAILURE(editProbe());
    expectNothingAt(250);
    expectReloadAt(500, kUnlitProbe);
    EXPECT_NE(pipelineOf(instance), before);
    EXPECT_FALSE(pipelineOf(instance).isNull());

    // With the last material sharing the shader gone, nothing is left to reload.
    store.destroy(instance);
    folder.touch("materials/unlit_probe.slang");
    expectNothingAt(750);
    expectNothingAt(1000);
}

TEST_F(MaterialReloaderTest, WhenAnInstanceTakesItsBasesPlaceAReloadedSourceIsCompiledOnceMore)
{
    const MaterialHandle base = makeBuilt(kUnlitProbe);
    const MaterialHandle instance = makeInstance(base, kUnlitProbe);
    expectNothingAt(0);
    ASSERT_NO_FATAL_FAILURE(editProbe());
    expectNothingAt(250);
    expectReloadAt(500, kUnlitProbe);
    expectNothingAt(750);

    store.destroy(base);
    const PipelineHandle before = pipelineOf(instance);
    expectReloadAt(1000, kUnlitProbe);
    EXPECT_NE(pipelineOf(instance), before);
    expectNothingAt(1250);
}

TEST_F(MaterialReloaderTest, AnEditMadeBeforeTheCheckThatFindsAMaterialShowsWithTheNextEdit)
{
    expectNothingAt(0);
    const MaterialHandle material = makeBuilt(kUnlitProbe);
    const PipelineHandle before = pipelineOf(material);
    ASSERT_NO_FATAL_FAILURE(editProbe());
    expectNothingAt(250);
    expectNothingAt(500);
    expectNothingAt(750);
    EXPECT_EQ(pipelineOf(material), before);

    folder.edit("materials/unlit_probe.slang", "pins.color = 0.5 * parameters", "pins.color = 0.25 * parameters");
    expectNothingAt(1000);
    expectReloadAt(1250, kUnlitProbe);
    EXPECT_NE(pipelineOf(material), before);
}

TEST_F(MaterialReloaderTest, ASourceThatDoesNotLoadWhenItsMaterialIsFoundIsReportedByThatUpdateOnce)
{
    folder.edit("materials/unlit_probe.slang", "UnlitPins pins;", "UnlitPins pins");
    static_cast<void>(makeBuilt(kUnlitProbe));
    EXPECT_TRUE(mentions(failureAt(0, kUnlitProbe), "unexpected"));
    expectNothingAt(250);
    expectNothingAt(500);
}

TEST_F(MaterialReloaderTest, WatchRefusesANullHandleAndASourceWithNoMaterialPath)
{
    const auto noMaterial = reloader().watch({}, folder.source(kUnlitProbe).view(), kUnlitProbe.layout);
    ASSERT_FALSE(noMaterial.has_value());
    EXPECT_EQ(noMaterial.error().code, ngen::ErrorCode::InvalidArgument);
    EXPECT_TRUE(mentions(noMaterial.error(), "watch: material")) << noMaterial.error().message;

    const auto noSource = reloader().watch(make(kUnlitProbe), {}, kUnlitProbe.layout);
    ASSERT_FALSE(noSource.has_value());
    EXPECT_EQ(noSource.error().code, ngen::ErrorCode::InvalidArgument);
    EXPECT_TRUE(mentions(noSource.error(), "watch: source")) << noSource.error().message;
}

TEST_F(MaterialReloaderTest, AMovedReloaderGoesOnWatching)
{
    static_cast<void>(makeWatched(kUnlitProbe));
    expectNothingAt(0);
    MaterialReloader moved = std::move(reloader());
    reloader() = std::move(moved);
    ASSERT_NO_FATAL_FAILURE(editProbe());
    expectNothingAt(250);
    expectReloadAt(500, kUnlitProbe);
}

// In an optimised build that is nothing. MSVC's Debug containers allocate for themselves, so there it is what the empty
// vector that is returned does.
TEST_F(MaterialReloaderTest, AnUpdateBetweenChecksAllocatesNothing)
{
    static_cast<void>(makeWatched(kUnlitProbe));
    static_cast<void>(makeWatched(kTestModel));
    expectNothingAt(0);
    ASSERT_NO_FATAL_FAILURE(editProbe());

    ASSERT_EQ(allocationsDuring([] { ::operator delete(::operator new(1)); }), 1u);
    const size_t emptyVector = allocationsDuring([] { const std::vector<MaterialReload> none; });
#ifdef NDEBUG
    ASSERT_EQ(emptyVector, 0u);
#endif
    EXPECT_EQ(allocationsDuring([&] { static_cast<void>(updateAt(249)); }), emptyVector);
}
