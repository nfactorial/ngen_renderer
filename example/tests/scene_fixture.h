// Spec: example. Behaviour changes go through it.
// What the fixtures of the examples' scenes on the fake device share: the renderer's fake-device test class, the
// renderer and the scene on it, and what was live before the scene was created.
#pragma once

#include "../support/scene.h"
#include "../support/shader.h"
#include "checked_fake_device.h"
#include "forwarding_device.h"

#include <ngen/platform/window.h>
#include <ngen/renderer/render_list.h>
#include <ngen/renderer/renderer.h>
#include <ngen/rhi/fake_device.h>

#include <gtest/gtest.h>

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace example::tests
{
    // A fixture derives from this, and calls makeRenderer and then makeScene, or takeScene, before its test runs.
    template <typename Scene> class SceneFixture : public ::testing::Test
    {
    protected:
        explicit SceneFixture(const uint32_t sampleCount = 1) : checked(sampleCount) {}

        void TearDown() override
        {
            EXPECT_TRUE(problems.empty()) << problems.front();
        }

        void makeRenderer(const ngen::renderer::RendererConfiguration &configuration)
        {
            auto created = ngen::renderer::Renderer::create(forwarding, configuration);
            ASSERT_TRUE(created.has_value()) << created.error().message;
            renderer = std::move(*created);
        }

        // Makes the scene with the compiled material at `materialPath`, then takes it.
        void makeScene(const char *const materialPath)
        {
            auto bytes = example::loadShader(materialPath);
            ASSERT_TRUE(bytes.has_value()) << bytes.error().message;
            takeScene(std::make_unique<Scene>(std::move(*bytes)));
        }

        // Keeps the scene, notes what is live before it is created and forgets the device calls made so far.
        void takeScene(std::unique_ptr<Scene> made)
        {
            scene = std::move(made);
            buffersBefore = device.liveBuffers();
            shadersBefore = device.liveShaders();
            pipelinesBefore = device.livePipelines();
            texturesBefore = device.liveTextures();
            samplersBefore = device.liveSamplers();
            groupsBefore = device.liveBindGroups();
            forwarding.forgetResourceCalls();
        }

        void createScene()
        {
            const auto created = scene->create(forwarding, *renderer);
            ASSERT_TRUE(created.has_value()) << created.error().message;
        }

        // The frame of that size the scene drew. The draw succeeds.
        [[nodiscard]] example::SceneFrame drawnFrame(const ngen::platform::PixelSize size = {640, 480})
        {
            example::SceneFrame frame;
            const auto result = scene->draw(frame, size);
            EXPECT_TRUE(result.has_value()) << result.error().message;
            return frame;
        }

        // The list of the frame the scene drew, for a scene that adds no action.
        [[nodiscard]] ngen::renderer::RenderList drawn(const ngen::platform::PixelSize size = {640, 480})
        {
            example::SceneFrame frame = drawnFrame(size);
            EXPECT_TRUE(frame.actions().empty());
            return std::move(frame.list);
        }

        // Finishes every frame, then begins and ends one, which frees what the finished frames were keeping.
        void finishFrames()
        {
            checked.finishFrames();
        }

        ngen::renderer::tests::CheckedFakeDevice checked;
        std::vector<std::string> &problems = checked.problems;
        ngen::rhi::FakeDevice &device = checked.device;
        ngen::renderer::tests::ForwardingDevice forwarding{device};
        std::unique_ptr<ngen::renderer::Renderer> renderer;
        std::unique_ptr<Scene> scene;
        size_t buffersBefore = 0;
        size_t shadersBefore = 0;
        size_t pipelinesBefore = 0;
        size_t texturesBefore = 0;
        size_t samplersBefore = 0;
        size_t groupsBefore = 0;
    };
} // namespace example::tests
