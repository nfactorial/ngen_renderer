// Spec: example. Behaviour changes go through it.
#include "../support/draw_frame.h"
#include "../support/texture.h"
#include "checked_fake_device.h"

#include <ngen/renderer/render_list.h>
#include <ngen/renderer/renderer.h>
#include <ngen/rhi/fake_device.h>

#include <gtest/gtest.h>

#include <array>
#include <cstddef>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <variant>
#include <vector>

namespace
{
    using example::FrameStep;
    using ngen::platform::PixelSize;

    // Draws one sprite in the main list's UI stage and one action on a texture of its own, or fails with `failure`.
    // Notes each size it is given and what the frame already held.
    class TestScene final : public example::Scene
    {
    public:
        [[nodiscard]] std::expected<void, ngen::Error> create(ngen::rhi::Device &device,
                                                              ngen::renderer::Renderer &renderer) override
        {
            ui = renderer.stage("UI").value();
            view = renderer.stageList("View").value();

            ngen::rhi::TextureDescription description{4, 4};
            const std::array<std::byte, 64> pixels{};
            auto sampled = example::createFilledTexture(device, description, pixels);
            if (!sampled)
            {
                return std::unexpected(std::move(sampled.error()));
            }
            description.renderTarget = true;
            auto drawnTo = device.createTexture(description);
            if (!drawnTo)
            {
                return std::unexpected(std::move(drawnTo.error()));
            }
            auto created = device.createSampler({});
            if (!created)
            {
                return std::unexpected(std::move(created.error()));
            }
            texture = *sampled;
            target = *drawnTo;
            sampler = *created;
            return {};
        }

        [[nodiscard]] std::expected<void, ngen::Error> draw(example::SceneFrame &frame, const PixelSize size) override
        {
            sizes.push_back(size);
            held.push_back(frame.list.sprites().size() + frame.list.lights().size() + frame.actions().size());
            if (failure)
            {
                return std::unexpected(*failure);
            }
            ngen::renderer::Sprite sprite;
            sprite.stage = ui;
            sprite.texture = texture;
            sprite.sampler = sampler;
            sprite.position = {0, 0};
            sprite.size = {4, 4};
            frame.list.add(sprite);
            frame.list.addLight(ngen::renderer::DirectionalLight{{0, -1, 0}, {1, 1, 1}, 1});
            frame.addAction(view, target);
            return {};
        }

        [[nodiscard]] std::vector<example::SceneMaterial> materials() const override
        {
            return {};
        }

        // The device goes with the test, and what is on it with the device.
        void destroy() noexcept override {}

        std::optional<ngen::Error> failure;
        std::vector<PixelSize> sizes;
        std::vector<size_t> held;
        ngen::renderer::StageId ui{};
        ngen::renderer::StageListId view{};
        ngen::rhi::TextureHandle texture;
        ngen::rhi::TextureHandle target;
        ngen::rhi::SamplerHandle sampler;
    };

    class DrawFrame : public ::testing::Test
    {
    protected:
        void SetUp() override
        {
            ngen::renderer::RendererConfiguration configuration;
            configuration.textureLists = {{"View", {ngen::rhi::TextureFormat::R8G8B8A8Unorm, 1}}};
            auto created = ngen::renderer::Renderer::create(device, configuration);
            ASSERT_TRUE(created.has_value()) << created.error().message;
            renderer = std::move(*created);
            const auto made = scene.create(device, *renderer);
            ASSERT_TRUE(made.has_value()) << made.error().message;
        }

        void TearDown() override
        {
            EXPECT_TRUE(checked.problems.empty()) << checked.problems.front();
        }

        ngen::renderer::tests::CheckedFakeDevice checked;
        ngen::rhi::FakeDevice &device = checked.device;
        std::unique_ptr<ngen::renderer::Renderer> renderer;
        TestScene scene;
        example::SceneFrame frame;
    };
} // namespace

TEST_F(DrawFrame, ADrawThatFailsReturnsItsErrorAndRendersNothing)
{
    scene.failure = ngen::makeError(ngen::ErrorCode::NotFound, "the scene's own failure");

    const auto step = example::drawFrame(scene, *renderer, frame, {640, 480});

    ASSERT_FALSE(step.has_value());
    EXPECT_EQ(step.error().code, ngen::ErrorCode::NotFound);
    EXPECT_EQ(step.error().message, "the scene's own failure");
    EXPECT_EQ(device.framesBegun(), 0u);
}

TEST_F(DrawFrame, TheListAndTheActionsTheSceneAddedAreRendered)
{
    const auto step = example::drawFrame(scene, *renderer, frame, {640, 480});

    ASSERT_TRUE(step.has_value()) << step.error().message;
    EXPECT_EQ(*step, FrameStep::Continue);
    ASSERT_EQ(device.frames().size(), 1u);
    size_t actionPasses = 0;
    size_t draws = 0;
    for (const ngen::rhi::RecordedCommand &command : device.frames()[0])
    {
        if (const auto *const begin = std::get_if<ngen::rhi::BeginRenderingCommand>(&command))
        {
            actionPasses += begin->target.texture == scene.target ? 1 : 0;
        }
        draws += std::holds_alternative<ngen::rhi::DrawCommand>(command) ? 1 : 0;
    }
    EXPECT_EQ(actionPasses, 1u);
    EXPECT_EQ(draws, 1u); // the main list's sprite
}

TEST_F(DrawFrame, EachFrameReachesTheSceneClearedWithTheSizeGiven)
{
    ASSERT_TRUE(example::drawFrame(scene, *renderer, frame, {640, 480}).has_value());
    ASSERT_TRUE(example::drawFrame(scene, *renderer, frame, {320, 200}).has_value());

    EXPECT_EQ(scene.held, (std::vector<size_t>{0, 0}));
    ASSERT_EQ(scene.sizes.size(), 2u);
    EXPECT_EQ(scene.sizes[0].width, 640u);
    EXPECT_EQ(scene.sizes[0].height, 480u);
    EXPECT_EQ(scene.sizes[1].width, 320u);
    EXPECT_EQ(scene.sizes[1].height, 200u);
    EXPECT_EQ(frame.actions().size(), 1u);
}

TEST(SceneFrame, AnActionAddedAfterAClearHasAnEmptyListAndWhatItWasAddedWith)
{
    const ngen::renderer::StageListId firstList{1};
    const ngen::renderer::StageListId secondList{2};
    const ngen::rhi::TextureHandle firstColor{1, 1};
    const ngen::rhi::TextureHandle firstDepth{2, 1};
    const ngen::rhi::TextureHandle secondColor{3, 1};
    example::SceneFrame frame;
    const ngen::renderer::DirectionalLight light{{0, -1, 0}, {1, 1, 1}, 1};
    // Everything a list can hold.
    const auto fill = [&light](ngen::renderer::RenderList &list)
    {
        list.add(ngen::renderer::DrawItem{});
        list.add(ngen::renderer::MeshItem{});
        list.add(ngen::renderer::Sprite{});
        list.setCamera(ngen::renderer::StageId{0}, {});
        list.setAmbient({1, 1, 1});
        list.addLight(light);
    };
    fill(frame.list);
    for (int i = 0; i < 2; ++i)
    {
        fill(frame.addAction(firstList, firstColor, firstDepth).list);
    }
    ASSERT_EQ(frame.actions().size(), 2u);

    frame.clear();

    EXPECT_TRUE(frame.actions().empty());
    EXPECT_TRUE(frame.list.items().empty());
    EXPECT_TRUE(frame.list.meshes().empty());
    EXPECT_TRUE(frame.list.sprites().empty());
    EXPECT_TRUE(frame.list.cameras().empty());
    EXPECT_TRUE(frame.list.lights().empty());
    EXPECT_EQ(frame.list.ambient(), (std::array<float, 3>{}));

    ngen::renderer::RenderToTextureAction &added = frame.addAction(secondList, secondColor);

    ASSERT_EQ(frame.actions().size(), 1u);
    EXPECT_EQ(&frame.actions()[0], &added);
    EXPECT_EQ(added.stageList, secondList);
    EXPECT_EQ(added.color, secondColor);
    EXPECT_TRUE(added.depth.isNull());
    EXPECT_TRUE(added.list.items().empty());
    EXPECT_TRUE(added.list.meshes().empty());
    EXPECT_TRUE(added.list.sprites().empty());
    EXPECT_TRUE(added.list.cameras().empty());
    EXPECT_TRUE(added.list.lights().empty());
    EXPECT_EQ(added.list.ambient(), (std::array<float, 3>{}));
    added.list.add(ngen::renderer::MeshItem{});
    EXPECT_EQ(frame.actions()[0].list.meshes().size(), 1u);
}

TEST(SceneFrame, TheActionsAddedAfterAClearUseTheStorageOfTheListsBefore)
{
    example::SceneFrame frame;
    std::vector<const ngen::renderer::MeshItem *> storage;
    for (int i = 0; i < 2; ++i)
    {
        frame.addAction({}, {}).list.add(ngen::renderer::MeshItem{});
    }
    for (const auto &action : frame.actions())
    {
        storage.push_back(action.list.meshes().data());
    }

    frame.clear();
    for (int i = 0; i < 2; ++i)
    {
        frame.addAction({}, {}).list.add(ngen::renderer::MeshItem{});
    }

    ASSERT_EQ(frame.actions().size(), 2u);
    EXPECT_EQ(frame.actions()[0].list.meshes().data(), storage[0]);
    EXPECT_EQ(frame.actions()[1].list.meshes().data(), storage[1]);
}

TEST_F(DrawFrame, ALostSurfaceWaits)
{
    device.failNextBeginFrame(ngen::makeError(ngen::ErrorCode::SurfaceLost, "lost"));

    const auto step = example::drawFrame(scene, *renderer, frame, {640, 480});

    ASSERT_TRUE(step.has_value()) << step.error().message;
    EXPECT_EQ(*step, FrameStep::Wait);
}

TEST_F(DrawFrame, AnyOtherRenderErrorIsReturned)
{
    device.failNextBeginFrame(ngen::makeError(ngen::ErrorCode::DeviceLost, "gone"));

    const auto step = example::drawFrame(scene, *renderer, frame, {640, 480});

    ASSERT_FALSE(step.has_value());
    EXPECT_EQ(step.error().code, ngen::ErrorCode::DeviceLost);
}
