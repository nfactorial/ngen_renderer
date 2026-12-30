// Spec: example-triangle. Behaviour changes go through it.
#include "scene_fixture.h"
#include "triangle.h"

#include <ngen/renderer/render_list.h>
#include <ngen/renderer/renderer.h>

#include <gtest/gtest.h>

namespace
{
    using ngen::renderer::FrameResult;
    using ngen::renderer::RenderList;

    class TriangleScene : public example::tests::SceneFixture<example::Triangle>
    {
    protected:
        void SetUp() override
        {
            ASSERT_NO_FATAL_FAILURE(makeRenderer({}));
            makeScene(NGEN_TEST_TRIANGLE_SHADER_PATH);
        }
    };
} // namespace

TEST_F(TriangleScene, ItHasNoMaterials)
{
    EXPECT_TRUE(renderer->materials().builtMaterials().empty());
    ASSERT_NO_FATAL_FAILURE(createScene());

    EXPECT_EQ(renderer->materials().size(), 0u);
    EXPECT_TRUE(renderer->materials().builtMaterials().empty());
    scene->destroy();
    EXPECT_TRUE(renderer->materials().builtMaterials().empty());
}

TEST_F(TriangleScene, DrawAddsOneDrawItemOfThreeVerticesInTheOpaqueStage)
{
    ASSERT_NO_FATAL_FAILURE(createScene());
    const RenderList list = drawn();

    ASSERT_EQ(list.items().size(), 1u);
    EXPECT_EQ(list.items()[0].stage, renderer->stage("Opaque").value());
    EXPECT_EQ(list.items()[0].vertexCount, 3u);
    const auto &vertexBuffers = list.items()[0].vertexBuffers;
    EXPECT_FALSE(vertexBuffers[0].buffer.isNull());
    for (size_t binding = 1; binding < vertexBuffers.size(); ++binding)
    {
        EXPECT_TRUE(vertexBuffers[binding].buffer.isNull()) << binding;
    }
    EXPECT_TRUE(list.meshes().empty());
    EXPECT_TRUE(list.sprites().empty());
    EXPECT_EQ(renderer->render(list).value(), FrameResult::Presented);
}
