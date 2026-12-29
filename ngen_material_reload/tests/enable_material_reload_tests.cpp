// Spec: material-reload. Behaviour changes go through it.
// enableMaterialReload on a renderer on a FakeDevice. The renderer's reloader goes by the real clock, so these tests wait
// for its checks.
#include <ngen/renderer/material_reloader.h>

#include "allocation_counter.h"
#include "error_mentions.h"
#include "material_folder.h"
#include "renderer_test_fixture.h"
#include "uncounted_device.h"

#include <gtest/gtest.h>

#include <chrono>
#include <cstddef>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

using namespace ngen::renderer;
using namespace ngen::renderer::tests;
using namespace ngen::rhi;

namespace
{
    struct Message
    {
        Severity severity;
        std::string text;
    };

    // A renderer with one mesh item of kUnlitProbe, whose build names the test's copy of its source.
    class EnableMaterialReloadTest : public RendererTest
    {
    protected:
        EnableMaterialReloadTest()
        {
            renderer = Renderer::create(counted, {}).value();
            const std::vector<std::byte> spirv = builtSpirv(kUnlitProbe);
            MaterialDescription description;
            description.spirv = spirv;
            description.build = {source.view(), kUnlitProbe.layout};
            description.parameters.resize(kUnlitProbe.layout.parameterSize);
            description.depth = false;
            material = renderer->materials().create(description).value();
            list.setCamera(StageId{1}, camera());
            list.add(mesh(StageId{1}, material, makeBuffer(), makeIndexBuffer()));
        }

        // The renderer uses the uncounted device, which goes before the base's members do.
        ~EnableMaterialReloadTest() override
        {
            renderer.reset();
        }

        // Keeps each message in `kept`, which outlives the renderer.
        static MessageSink sinkOf(std::vector<Message> &kept)
        {
            return [&kept](const Severity severity, const std::string_view text) {
                kept.push_back({severity, std::string(text)});
            };
        }

        // Draws the frame, which must be presented with the mesh item in it, and gives the pipeline it was drawn with.
        PipelineHandle draw()
        {
            const auto result = renderer->render(list);
            EXPECT_TRUE(result.has_value()) << result.error().message;
            EXPECT_EQ(result.value_or(FrameResult::Skipped), FrameResult::Presented);
            const std::vector<PipelineHandle> bound = pipelinesBoundIn(device.frames().back());
            EXPECT_EQ(bound.size(), 1u);
            return bound.empty() ? PipelineHandle{} : bound.front();
        }

        // Waits until a render makes another check.
        static void waitForACheck()
        {
            std::this_thread::sleep_for(std::chrono::milliseconds(260));
        }

        // Draws two frames, each with a check: the first sees a file that has changed, and the second that it has
        // settled. Gives the pipeline the second was drawn with.
        PipelineHandle drawUntilSettled()
        {
            waitForACheck();
            draw();
            waitForACheck();
            return draw();
        }

        // Halves the colour kUnlitProbe draws.
        void editProbe()
        {
            folder.edit("materials/unlit_probe.slang", "pins.color = parameters", "pins.color = 0.5 * parameters");
        }

        MaterialFolder folder;
        const CopiedSource source = folder.source(kUnlitProbe);
        std::vector<Message> messages;
        UncountedDevice counted{device};
        MaterialHandle material;
        RenderList list;
    };
} // namespace

TEST_F(EnableMaterialReloadTest, AFrameAfterAnEditHasSettledDrawsWithANewPipelineAndTheSinkIsToldOnce)
{
    ASSERT_TRUE(enableMaterialReload(*renderer, sinkOf(messages)).has_value());
    const PipelineHandle before = draw();
    ASSERT_NO_FATAL_FAILURE(editProbe());

    const PipelineHandle after = drawUntilSettled();

    EXPECT_NE(after, before);
    EXPECT_EQ(after, renderer->materials().find(material)->pipeline);
    ASSERT_EQ(messages.size(), 1u);
    EXPECT_EQ(messages[0].severity, Severity::Info);
    EXPECT_EQ(messages[0].text, "reloaded " + source.material);
    EXPECT_EQ(drawUntilSettled(), after);
    EXPECT_EQ(messages.size(), 1u);
}

TEST_F(EnableMaterialReloadTest, AnEditThatDoesNotCompileSendsOneErrorAndTheFrameIsDrawnAsBefore)
{
    ASSERT_TRUE(enableMaterialReload(*renderer, sinkOf(messages)).has_value());
    const PipelineHandle before = draw();
    folder.edit("materials/unlit_probe.slang", "UnlitPins pins;", "UnlitPins pins");

    EXPECT_EQ(drawUntilSettled(), before);

    ASSERT_EQ(messages.size(), 1u);
    EXPECT_EQ(messages[0].severity, Severity::Error);
    EXPECT_TRUE(messages[0].text.starts_with("update: " + source.material + ": ")) << messages[0].text;
    EXPECT_NE(messages[0].text.find("unexpected"), std::string::npos) << messages[0].text;
    EXPECT_EQ(drawUntilSettled(), before);
    EXPECT_EQ(messages.size(), 1u);
}

TEST_F(EnableMaterialReloadTest, AnEmptySinkIsTheDefaultOne)
{
    ASSERT_TRUE(enableMaterialReload(*renderer).has_value());
    draw();
    folder.edit("materials/unlit_probe.slang", "UnlitPins pins;", "UnlitPins pins");
    ::testing::internal::CaptureStderr();
    drawUntilSettled();
    const std::string written = ::testing::internal::GetCapturedStderr();
    EXPECT_NE(written.find("update: " + source.material + ": "), std::string::npos) << written;
}

TEST_F(EnableMaterialReloadTest, CallingItAgainReplacesTheReloader)
{
    std::vector<Message> first;
    ASSERT_TRUE(enableMaterialReload(*renderer, sinkOf(first)).has_value());
    draw();
    ASSERT_TRUE(enableMaterialReload(*renderer, sinkOf(messages)).has_value());
    const PipelineHandle before = draw();
    ASSERT_NO_FATAL_FAILURE(editProbe());
    EXPECT_NE(drawUntilSettled(), before);
    EXPECT_EQ(messages.size(), 1u);
    EXPECT_TRUE(first.empty());
}

// In an optimised build that is nothing. MSVC's Debug containers allocate for themselves, so there it is what the empty
// vector update returns does, beside what the frame does without the reloader.
TEST_F(EnableMaterialReloadTest, AFrameBetweenChecksAllocatesNothingMoreThanWithoutTheReloader)
{
    ASSERT_EQ(allocationsDuring([] { ::operator delete(::operator new(1)); }), 1u);
    const size_t emptyVector = allocationsDuring([] { const std::vector<MaterialReload> none; });
    static_cast<void>(allocationsOf(counted, *renderer, list));
    const size_t without = allocationsOf(counted, *renderer, list);
#ifdef NDEBUG
    ASSERT_EQ(emptyVector, 0u);
    ASSERT_EQ(without, 0u);
#endif

    ASSERT_TRUE(enableMaterialReload(*renderer, sinkOf(messages)).has_value());
    draw();
    // The check that finds the material loads its source, which may take longer than the time between two checks. This
    // one only looks at its files, so the frame after it makes none.
    waitForACheck();
    EXPECT_GT(allocationsOf(counted, *renderer, list), without + emptyVector);
    EXPECT_EQ(allocationsOf(counted, *renderer, list), without + emptyVector);

    // The material was found: an edit reloads it.
    ASSERT_NO_FATAL_FAILURE(editProbe());
    drawUntilSettled();
    EXPECT_EQ(messages.size(), 1u);
}
