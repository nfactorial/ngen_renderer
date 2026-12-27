// Spec: renderer. Behaviour changes go through it.
#include "frame_steps.h"

#include <algorithm>
#include <array>
#include <optional>
#include <string>
#include <utility>

namespace ngen::renderer
{
    namespace
    {
        // `view` is column-major, so element (row r, column c) is at c * 4 + r and the translation is 12 to 14. A view
        // is rigid, so the inverse of its rotation R is its transpose.
        std::array<float, 4> cameraPosition(const Matrix4 &view)
        {
            std::array<float, 4> position{0, 0, 0, 1};
            for (size_t column = 0; column < 3; ++column)
            {
                for (size_t row = 0; row < 3; ++row)
                {
                    position[column] -= view[column * 4 + row] * view[12 + row];
                }
            }
            return position;
        }
    } // namespace

    std::array<float, 36> cameraBlock(const Camera &camera)
    {
        std::array<float, 36> block{};
        std::ranges::copy(camera.view, block.begin());
        std::ranges::copy(camera.projection, block.begin() + camera.view.size());
        std::ranges::copy(cameraPosition(camera.view), block.begin() + camera.view.size() * 2);
        return block;
    }

    const Camera *cameraOf(const RenderList &list, const StageId stage)
    {
        for (const StageCamera &entry : list.cameras())
        {
            if (entry.stage == stage)
            {
                return &entry.camera;
            }
        }
        return nullptr;
    }

    std::expected<void, ngen::Error> checkList(const RenderList &list, const RendererConfiguration &configuration,
                                               const MaterialStore &materials)
    {
        const size_t stageCount = configuration.stages.size();
        const std::span<const DrawItem> items = list.items();
        for (size_t i = 0; i < items.size(); ++i)
        {
            if (items[i].stage.index >= stageCount)
            {
                return std::unexpected(makeError(
                    ErrorCode::InvalidArgument, "render: draw item " + std::to_string(i) + " names stage " +
                                                    std::to_string(items[i].stage.index) +
                                                    ", which is not configured"));
            }
            if (items[i].vertexCount == 0)
            {
                return std::unexpected(makeError(ErrorCode::InvalidArgument,
                                                 "render: draw item " + std::to_string(i) + " has no vertices"));
            }
        }

        for (const StageCamera &entry : list.cameras())
        {
            if (entry.stage.index >= stageCount)
            {
                return std::unexpected(makeError(ErrorCode::InvalidArgument,
                                                 "render: a camera is set for stage " +
                                                     std::to_string(entry.stage.index) +
                                                     ", which is not configured"));
            }
        }

        const std::span<const MeshItem> meshes = list.meshes();
        for (size_t i = 0; i < meshes.size(); ++i)
        {
            if (meshes[i].stage.index >= stageCount)
            {
                return std::unexpected(makeError(
                    ErrorCode::InvalidArgument, "render: mesh item " + std::to_string(i) + " names stage " +
                                                    std::to_string(meshes[i].stage.index) +
                                                    ", which is not configured"));
            }
            if (meshes[i].indexCount == 0)
            {
                return std::unexpected(makeError(ErrorCode::InvalidArgument,
                                                 "render: mesh item " + std::to_string(i) + " has no indices"));
            }
            if (cameraOf(list, meshes[i].stage) == nullptr)
            {
                return std::unexpected(makeError(
                    ErrorCode::InvalidArgument, "render: mesh item " + std::to_string(i) + " is in stage \"" +
                                                    configuration.stages[meshes[i].stage.index].name +
                                                    "\", which has no camera in the list"));
            }
            const MaterialBinding *const material = materials.find(meshes[i].material);
            if (material == nullptr)
            {
                return std::unexpected(makeError(ErrorCode::InvalidArgument,
                                                 "render: mesh item " + std::to_string(i) +
                                                     " names a material that is not live in the renderer"));
            }
            if (material->vertexLayout != meshes[i].vertexLayout)
            {
                return std::unexpected(makeError(ErrorCode::InvalidArgument,
                                                 "render: mesh item " + std::to_string(i) +
                                                     " has a vertexLayout that is not its material's"));
            }
            if (const auto packed = packLightSet(meshes[i].lights, list.lights().size()); !packed)
            {
                return std::unexpected(
                    makeError(ErrorCode::InvalidArgument,
                              "render: mesh item " + std::to_string(i) + " has lights that are not valid: " +
                                  packed.error().message));
            }
        }

        const std::span<const Sprite> sprites = list.sprites();
        for (size_t i = 0; i < sprites.size(); ++i)
        {
            if (sprites[i].stage.index >= stageCount)
            {
                return std::unexpected(makeError(
                    ErrorCode::InvalidArgument, "render: sprite " + std::to_string(i) + " names stage " +
                                                    std::to_string(sprites[i].stage.index) +
                                                    ", which is not configured"));
            }
            // Written so a NaN component is rejected too.
            if (!(sprites[i].size[0] > 0) || !(sprites[i].size[1] > 0))
            {
                return std::unexpected(makeError(ErrorCode::InvalidArgument,
                                                 "render: sprite " + std::to_string(i) +
                                                     " has a width or height that is not above 0"));
            }
        }
        return {};
    }

    std::vector<StageDraws> stageDraws(const RenderList &list, const size_t stageCount)
    {
        std::vector<StageDraws> stages(stageCount);
        for (const DrawItem &item : list.items())
        {
            stages[item.stage.index].items.push_back(&item);
        }
        for (const MeshItem &mesh : list.meshes())
        {
            stages[mesh.stage.index].meshes.push_back(&mesh);
        }
        return stages;
    }

    namespace
    {
        // The forward shader's push constants: a mesh's world matrix then its packed light set.
        constexpr size_t kMeshPushBytes = sizeof(Matrix4) + kLightSetBytes;

        // Binds `group` at BindingSlot::Material unless it is null or `bound`, the group already bound there since the
        // last pipeline bind.
        void bindMaterialGroup(rhi::CommandList &commands, const rhi::BindGroupHandle group, rhi::BindGroupHandle &bound)
        {
            if (!group.isNull() && !(group == bound))
            {
                commands.bindGroup(rhi::BindingSlot::Material, group);
                bound = group;
            }
        }

        // Draws the items in order, binding a pipeline only when it differs from the one bound in this pass. Binding a
        // pipeline clears every group and the push constants, so the frame group is bound after each one, an item's
        // group is bound again, and each item with push constants pushes its own.
        void recordItems(rhi::CommandList &commands, const rhi::BindGroupHandle frameGroup,
                         const std::span<const DrawItem *const> items)
        {
            std::optional<rhi::PipelineHandle> bound;
            rhi::BindGroupHandle boundGroup; // null while no material group is bound
            for (const DrawItem *item : items)
            {
                if (!bound || !(*bound == item->pipeline))
                {
                    commands.bindPipeline(item->pipeline);
                    commands.bindGroup(rhi::BindingSlot::Frame, frameGroup);
                    bound = item->pipeline;
                    boundGroup = {};
                }
                bindMaterialGroup(commands, item->group, boundGroup);
                for (const VertexBufferBinding &vertexBuffer : item->vertexBuffers)
                {
                    commands.bindVertexBuffer(vertexBuffer.binding, vertexBuffer.buffer, vertexBuffer.offset);
                }
                if (!item->pushConstants.empty())
                {
                    commands.pushConstants(item->pushConstants);
                }
                commands.draw(item->vertexCount, item->instanceCount, item->firstVertex, item->firstInstance);
            }
        }

        // Draws the mesh items in order with their materials' pipelines and groups. They track their own bound pipeline
        // and material group, starting unbound, so the first one binds its pipeline even when a draw item left the same
        // one bound: that bind is what the camera group follows, since a draw item's pipeline declares no Pass layout.
        // Binding a pipeline clears every group, so the frame and camera groups are bound after each one, and the
        // material group is bound again.
        // `checkList` guarantees every material is live and every light set fits the pool of `poolSize` lights, and
        // nothing destroys a material while the graph runs.
        void recordMeshes(rhi::CommandList &commands, const rhi::BindGroupHandle frameGroup,
                          const rhi::BindGroupHandle cameraGroup, const MaterialStore &materials,
                          const size_t poolSize, const std::span<const MeshItem *const> meshes)
        {
            std::optional<rhi::PipelineHandle> boundPipeline;
            rhi::BindGroupHandle boundGroup; // null while no material group is bound
            for (const MeshItem *mesh : meshes)
            {
                const MaterialBinding &binding = *materials.find(mesh->material);
                if (!boundPipeline || !(*boundPipeline == binding.pipeline))
                {
                    commands.bindPipeline(binding.pipeline);
                    commands.bindGroup(rhi::BindingSlot::Frame, frameGroup);
                    commands.bindGroup(rhi::BindingSlot::Pass, cameraGroup);
                    boundPipeline = binding.pipeline;
                    boundGroup = {};
                }
                bindMaterialGroup(commands, binding.group, boundGroup);
                for (const VertexBufferBinding &vertexBuffer : mesh->vertexBuffers)
                {
                    commands.bindVertexBuffer(vertexBuffer.binding, vertexBuffer.buffer, vertexBuffer.offset);
                }
                commands.bindIndexBuffer(mesh->indexBuffer.buffer, mesh->indexBuffer.type, mesh->indexBuffer.offset);
                std::array<std::byte, kMeshPushBytes> push;
                const std::span<const std::byte> world = std::as_bytes(std::span(mesh->world));
                const auto lights = packLightSet(mesh->lights, poolSize).value();
                std::ranges::copy(world, push.begin());
                std::ranges::copy(lights, push.begin() + world.size());
                commands.pushConstants(push);
                commands.drawIndexed(mesh->indexCount, 1, mesh->firstIndex, mesh->vertexOffset, 0);
            }
        }
    } // namespace

    RenderGraph buildFrameGraph(const RendererConfiguration &configuration, const std::span<const StageDraws> stages,
                                const SpriteFrame &sprites, const rhi::BindGroupHandle frameGroup,
                                const MaterialStore &materials, const size_t lightCount)
    {
        RenderGraph graph;
        const ResourceId image = graph.importTarget(rhi::SwapChainImage{}, rhi::ResourceState::Undefined);
        std::optional<ResourceId> depthImage; // imported once, by the first pass with depth
        bool addedPass = false;
        for (size_t i = 0; i < stages.size(); ++i)
        {
            const StageDraws &draws = stages[i];
            if (draws.items.empty() && draws.meshes.empty() && !sprites.hasSprites(i))
            {
                continue;
            }
            const bool hasDepth = configuration.stages[i].depth;
            PassDescription pass;
            pass.name = configuration.stages[i].name;
            pass.order = static_cast<int32_t>(i);
            pass.color.target = image;
            if (!addedPass)
            {
                pass.color.clear = configuration.clearColor;
                addedPass = true;
            }
            if (hasDepth)
            {
                if (!depthImage)
                {
                    depthImage = graph.importTarget(rhi::SwapChainDepth{}, rhi::ResourceState::Undefined);
                }
                pass.depth = DepthWrite{*depthImage, 0};
            }
            pass.record = [&draws, stage = i, hasDepth, frameGroup, &materials, lightCount,
                           &sprites](rhi::CommandList &recorder) {
                recordItems(recorder, frameGroup, draws.items);
                recordMeshes(recorder, frameGroup, draws.cameraGroup, materials, lightCount, draws.meshes);
                sprites.record(stage, hasDepth, frameGroup, recorder);
            };
            graph.addPass(std::move(pass));
        }
        if (!addedPass)
        {
            PassDescription pass;
            pass.name = "Clear";
            pass.color = {image, configuration.clearColor};
            pass.record = [](rhi::CommandList &) {};
            graph.addPass(std::move(pass));
        }
        return graph;
    }
} // namespace ngen::renderer
