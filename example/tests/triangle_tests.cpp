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

TEST_F(TriangleScene, DrawAddsOneDrawItemOfThreeVerticesInTheOpaqueStage)
{
    ASSERT_NO_FATAL_FAILURE(createScene());
    const RenderList list = drawn();

    ASSERT_EQ(list.items().size(), 1u);
    EXPECT_EQ(list.items()[0].stage, renderer->stage("Opaque").value());
    EXPECT_EQ(list.items()[0].vertexCount, 3u);
    ASSERT_EQ(list.items()[0].vertexBuffers.size(), 1u);
    EXPECT_EQ(list.items()[0].vertexBuffers[0].binding, 0u);
    EXPECT_TRUE(list.meshes().empty());
    EXPECT_TRUE(list.sprites().empty());
    EXPECT_EQ(renderer->render(list).value(), FrameResult::Presented);
}
