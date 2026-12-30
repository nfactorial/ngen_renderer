// Spec: example. Behaviour changes go through it.
// What the fixtures of the examples' scenes on the fake device share: the renderer's fake-device test class, the
// renderer and the scene on it, and what was live before the scene was created.
#pragma once

#include "../support/scene.h"
#include "../support/shader.h"
#include "checked_fake_device.h"
#include "forwarding_device.h"
#include "recorded_frame.h"

#include <ngen/platform/window.h>
#include <ngen/renderer/render_list.h>
#include <ngen/renderer/renderer.h>
#include <ngen/rhi/fake_device.h>

#include <gtest/gtest.h>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace example::tests
{
    // A fixture derives from this, and calls makeRenderer, or remakeRenderer, and then makeScene, or takeScene, before
    // its test runs.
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

        // Drops any scene and renderer of before, then makes a renderer of that configuration.
        void remakeRenderer(const ngen::renderer::RendererConfiguration &configuration)
        {
            scene.reset();
            renderer.reset();
            ASSERT_NO_FATAL_FAILURE(makeRenderer(configuration));
            // Frees what an earlier renderer left for the frames to finish with.
            ASSERT_NO_FATAL_FAILURE(finishFrames());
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

        // Renders the frame, and gives its passes.
        [[nodiscard]] std::vector<Pass> render(const example::SceneFrame &frame)
        {
            const size_t before = device.frames().size();
            const auto rendered = renderer->render(frame.list, frame.actions());
            EXPECT_TRUE(rendered.has_value()) << rendered.error().message;
            EXPECT_EQ(device.frames().size(), before + 1);
            return device.frames().size() > before ? passesOf(device.frames().back()) : std::vector<Pass>{};
        }

        [[nodiscard]] ngen::rhi::TextureDescription descriptionOf(const ngen::rhi::TextureHandle texture)
        {
            const auto description = device.textureDescription(texture);
            EXPECT_TRUE(description.has_value());
            return description.value_or(ngen::rhi::TextureDescription{0, 0});
        }

        // What the group was made from.
        [[nodiscard]] ngen::rhi::BindGroupDescription groupDescription(const ngen::rhi::BindGroupHandle group)
        {
            const auto found = std::ranges::find(forwarding.createdBindGroups, group);
            EXPECT_NE(found, forwarding.createdBindGroups.end());
            if (found == forwarding.createdBindGroups.end())
            {
                return {};
            }
            return forwarding.bindGroupDescriptions.at(
                static_cast<size_t>(found - forwarding.createdBindGroups.begin()));
        }

        // What reloading asks of the store, for a scene with materials: its builtMaterials() is empty before create and
        // after destroy; between them it has `count` entries, one for each shader, each a live material built from
        // `materialFile` with `layout`, such that replacing the shader of each, with the compiled one at
        // `materialPath`, gives every mesh item of the next frame another pipeline.
        void expectMaterialsToBeReloadable(const char *const materialPath, const size_t count,
                                           const std::string_view materialFile,
                                           const ngen::renderer::MaterialLayout &layout)
        {
            const auto bytes = example::loadShader(materialPath);
            ASSERT_TRUE(bytes.has_value()) << bytes.error().message;
            EXPECT_TRUE(renderer->materials().builtMaterials().empty());
            ASSERT_NO_FATAL_FAILURE(createScene());

            const std::vector<ngen::renderer::BuiltMaterial> materials = renderer->materials().builtMaterials();
            ASSERT_EQ(materials.size(), count);
            for (const ngen::renderer::BuiltMaterial &entry : materials)
            {
                EXPECT_TRUE(renderer->materials().contains(entry.material));
                const ngen::renderer::MaterialSource &built = entry.build.source;
                const std::filesystem::path source = fromRoot(built.material);
                EXPECT_TRUE(std::filesystem::is_regular_file(source)) << built.material;
                EXPECT_EQ(source.filename(), pathOf(materialFile));
                // A model of the game's, when the material has one.
                EXPECT_TRUE(built.model.empty() || std::filesystem::is_regular_file(fromRoot(built.model)));
                EXPECT_EQ(entry.build.layout.parameterSize, layout.parameterSize);
                EXPECT_EQ(entry.build.layout.fields.data(), layout.fields.data());
                EXPECT_EQ(entry.build.layout.resources.data(), layout.resources.data());
            }

            const example::SceneFrame before = drawnFrame();
            const std::vector<ngen::rhi::PipelineHandle> old = meshPipelines(before);
            ASSERT_FALSE(old.empty());
            for (const ngen::renderer::BuiltMaterial &entry : materials)
            {
                const auto replaced = renderer->materials().replaceShader(entry.material, *bytes);
                ASSERT_TRUE(replaced.has_value()) << replaced.error().message;
            }
            const example::SceneFrame next = drawnFrame();
            const std::vector<ngen::rhi::PipelineHandle> replaced = meshPipelines(next);
            ASSERT_EQ(replaced.size(), old.size());
            for (size_t i = 0; i < old.size(); ++i)
            {
                EXPECT_NE(replaced[i], old[i]) << "mesh item " << i;
            }
            static_cast<void>(render(next));

            scene->destroy();
            EXPECT_TRUE(renderer->materials().builtMaterials().empty());
        }

        // Nothing the scene made is live. `pages` is the pages of parameter storage the material store keeps, and
        // `spriteGroups` the groups the renderer keeps for the textures it has drawn the scene's sprites with.
        void expectNothingLive(const size_t pages, const size_t spriteGroups = 0)
        {
            EXPECT_EQ(renderer->materials().size(), 0u);
            EXPECT_EQ(device.liveBindGroups(), groupsBefore + spriteGroups);
            EXPECT_EQ(device.liveTextures(), texturesBefore);
            EXPECT_EQ(device.liveSamplers(), samplersBefore);
            EXPECT_EQ(device.livePipelines(), pipelinesBefore);
            EXPECT_EQ(device.liveShaders(), shadersBefore);
            EXPECT_EQ(device.liveBuffers(), buffersBefore + pages);
        }

        // Creates the scene expecting it to fail, then destroys it.
        void failToCreateAndDestroy(const ngen::ErrorCode code, const size_t pages)
        {
            const auto created = scene->create(forwarding, *renderer);
            ASSERT_FALSE(created.has_value());
            EXPECT_EQ(created.error().code, code);
            scene->destroy();
            ASSERT_NO_FATAL_FAILURE(finishFrames());
            expectNothingLive(pages);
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

    private:
        // A path given in UTF-8, as a material's sources are.
        [[nodiscard]] static std::filesystem::path pathOf(const std::string_view utf8)
        {
            return std::u8string(utf8.begin(), utf8.end());
        }

        // The file a material's source path names, a relative one being from the project's root.
        [[nodiscard]] static std::filesystem::path fromRoot(const std::string_view utf8)
        {
            return pathOf(NGEN_TEST_PROJECT_ROOT) / pathOf(utf8);
        }

        // The pipeline each mesh item of the frame is drawn with: the main list's, then each action's.
        [[nodiscard]] std::vector<ngen::rhi::PipelineHandle> meshPipelines(const example::SceneFrame &frame) const
        {
            std::vector<ngen::rhi::PipelineHandle> pipelines;
            const auto add = [&](const ngen::renderer::RenderList &list, const ngen::renderer::StageListId stageList)
            {
                for (const auto &item : list.meshes())
                {
                    const auto *const binding = renderer->materials().find(item.material, stageList);
                    EXPECT_NE(binding, nullptr);
                    pipelines.push_back(binding != nullptr ? binding->pipeline : ngen::rhi::PipelineHandle{});
                }
            };
            add(frame.list, {});
            for (const auto &action : frame.actions())
            {
                add(action.list, action.stageList);
            }
            return pipelines;
        }
    };
} // namespace example::tests
