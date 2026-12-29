// Spec: renderer. Behaviour changes go through it.
#include "renderer_test_fixture.h"

#include <ngen/renderer/frame_hook.h>

#include <functional>
#include <memory>
#include <utility>
#include <vector>

using namespace ngen::renderer;
using namespace ngen::renderer::tests;
using namespace ngen::rhi;

namespace
{
    // What the hooks of a test were asked and when they ended.
    struct HookLog
    {
        std::vector<const MaterialStore *> calls; // the materials each was given
        size_t destroyed = 0;
    };

    // Runs one function before each frame and another when it is destroyed, and logs both.
    class LoggingHook final : public FrameHook
    {
    public:
        explicit LoggingHook(HookLog &log, std::function<void(MaterialStore &)> before = {},
                             std::function<void()> ending = {})
            : log_(log), before_(std::move(before)), ending_(std::move(ending))
        {
        }

        ~LoggingHook() override
        {
            ++log_.destroyed;
            if (ending_)
            {
                ending_();
            }
        }

        void beforeFrame(MaterialStore &materials) override
        {
            log_.calls.push_back(&materials);
            if (before_)
            {
                before_(materials);
            }
        }

    private:
        HookLog &log_;
        std::function<void(MaterialStore &)> before_;
        std::function<void()> ending_;
    };

    class RendererFrameHookTest : public RendererTest
    {
    protected:
        // The renderer goes before the log its hook writes to.
        ~RendererFrameHookTest() override
        {
            renderer.reset();
        }

        // A list that draws one mesh item of the material.
        RenderList listOf(const MaterialHandle material)
        {
            RenderList list;
            list.setCamera(StageId{1}, camera());
            list.add(mesh(StageId{1}, material, makeBuffer(), makeIndexBuffer()));
            return list;
        }

        HookLog log;
    };
} // namespace

TEST_F(RendererFrameHookTest, AShaderTheHookReplacesIsTheOneTheFrameDrawsWith)
{
    const MaterialHandle material = makeMaterial(*renderer, false);
    const PipelineHandle before = renderer->materials().find(material)->pipeline;
    renderer->setFrameHook(std::make_unique<LoggingHook>(log, [&](MaterialStore &materials) {
        EXPECT_TRUE(materials.replaceShader(material, kBytecode).has_value());
    }));

    ASSERT_TRUE(renderer->render(listOf(material)).has_value());

    EXPECT_EQ(log.calls, std::vector<const MaterialStore *>{&renderer->materials()});
    const PipelineHandle after = renderer->materials().find(material)->pipeline;
    EXPECT_NE(after, before);
    EXPECT_EQ(pipelinesBoundIn(onlyFrame()), std::vector<PipelineHandle>{after});
}

TEST_F(RendererFrameHookTest, TheHookIsCalledBeforeRenderChecksItsLists)
{
    const MaterialHandle material = makeMaterial(*renderer, false);
    renderer->setFrameHook(
        std::make_unique<LoggingHook>(log, [&](MaterialStore &materials) { materials.destroy(material); }));

    const auto result = renderer->render(listOf(material));

    ASSERT_FALSE(result.has_value());
    EXPECT_TRUE(mentions(result.error(), "mesh item 0")) << result.error().message;
    EXPECT_TRUE(device.frames().empty());
}

TEST_F(RendererFrameHookTest, TheHookIsCalledOnceByEveryRenderWhateverItReturnsUntilItIsTakenAway)
{
    RendererConfiguration configuration;
    configuration.budget.draws = 1;
    renderer = Renderer::create(device, configuration).value();
    renderer->setFrameHook(std::make_unique<LoggingHook>(log));

    EXPECT_EQ(renderer->render(RenderList{}).value(), FrameResult::Presented);
    EXPECT_EQ(log.calls.size(), 1u);

    device.onSuspended();
    EXPECT_EQ(renderer->render(RenderList{}).value(), FrameResult::Skipped);
    EXPECT_EQ(log.calls.size(), 2u);
    ASSERT_TRUE(device
                    .onResumed(ngen::platform::NativeWindow{ngen::platform::Win32Handles{}}, PixelSize{640, 480})
                    .has_value());

    RenderList over = listOf(makeMaterial(*renderer, false));
    over.add(MeshItem(over.meshes()[0]));
    const auto refused = renderer->render(over);
    ASSERT_FALSE(refused.has_value());
    EXPECT_TRUE(mentions(refused.error(), "draws")) << refused.error().message;
    EXPECT_EQ(log.calls.size(), 3u);

    EXPECT_EQ(log.destroyed, 0u);
    renderer->setFrameHook(nullptr);
    EXPECT_EQ(log.destroyed, 1u);
    EXPECT_EQ(renderer->render(RenderList{}).value(), FrameResult::Presented);
    EXPECT_EQ(log.calls.size(), 3u);
}

TEST_F(RendererFrameHookTest, SettingAHookReplacesTheOneBeforeIt)
{
    HookLog other;
    renderer->setFrameHook(std::make_unique<LoggingHook>(log));
    renderer->setFrameHook(std::make_unique<LoggingHook>(other));
    EXPECT_EQ(log.destroyed, 1u);
    ASSERT_TRUE(renderer->render(RenderList{}).has_value());
    EXPECT_TRUE(log.calls.empty());
    EXPECT_EQ(other.calls.size(), 1u);
    renderer->setFrameHook(nullptr);
}

TEST_F(RendererFrameHookTest, AMovedToRendererCallsTheHookWithItsOwnMaterials)
{
    renderer->setFrameHook(std::make_unique<LoggingHook>(log));
    Renderer moved = std::move(*renderer);
    EXPECT_EQ(moved.render(RenderList{}).value(), FrameResult::Presented);
    EXPECT_EQ(log.calls, std::vector<const MaterialStore *>{&moved.materials()});
    EXPECT_EQ(log.destroyed, 0u);
}

TEST_F(RendererFrameHookTest, ARendererAssignedToDestroysItsHookBeforeItsMaterialsAndTakesTheOthers)
{
    const MaterialHandle material = makeMaterial(*renderer, false);
    bool live = false;
    renderer->setFrameHook(std::make_unique<LoggingHook>(
        log, nullptr, [&] { live = renderer->materials().contains(material); }));
    Renderer other = std::move(*Renderer::create(device, {}).value());
    HookLog otherLog;
    other.setFrameHook(std::make_unique<LoggingHook>(otherLog));

    *renderer = std::move(other);

    EXPECT_EQ(log.destroyed, 1u);
    EXPECT_TRUE(live);
    EXPECT_FALSE(renderer->materials().contains(material));
    EXPECT_EQ(renderer->render(RenderList{}).value(), FrameResult::Presented);
    EXPECT_TRUE(log.calls.empty());
    EXPECT_EQ(otherLog.calls, std::vector<const MaterialStore *>{&renderer->materials()});
    EXPECT_EQ(otherLog.destroyed, 0u);
    renderer->setFrameHook(nullptr);
}

TEST_F(RendererFrameHookTest, ARendererDestroysItsHookBeforeItsMaterials)
{
    ForwardingDevice forwarding(device);
    renderer = Renderer::create(forwarding, {}).value();
    makeMaterial(*renderer, false);
    std::vector<Destroyed> before{Destroyed::Pipeline}; // what the renderer had destroyed when its hook ended
    renderer->setFrameHook(std::make_unique<LoggingHook>(log, nullptr, [&] { before = forwarding.destroyed; }));

    renderer.reset();

    EXPECT_EQ(log.destroyed, 1u);
    EXPECT_TRUE(before.empty());
    EXPECT_FALSE(forwarding.destroyed.empty());
}
