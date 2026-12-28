// Spec: renderer. Behaviour changes go through it.
#include "frame_steps.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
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

    namespace
    {
        std::unexpected<ngen::Error> invalid(std::string message)
        {
            return std::unexpected(makeError(ErrorCode::InvalidArgument, std::move(message)));
        }

        // The texture stage list of an id that isAction and is one of the configuration's.
        const TextureStageList &textureStageList(const RendererConfiguration &configuration,
                                                 const StageListId stageList)
        {
            return configuration.textureLists[stageList.index - 1];
        }

        // Whether a stage of any of the configuration's lists has the material. A material names at least one, so a live
        // one has.
        bool isLive(const MaterialHandle material, const RendererConfiguration &configuration,
                    const MaterialStore &materials)
        {
            for (uint32_t list = 0; list <= configuration.textureLists.size(); ++list)
            {
                if (materials.find(material, StageListId{list}) != nullptr)
                {
                    return true;
                }
            }
            return false;
        }

        // checkList, whose messages start with `call`.
        [[nodiscard]] std::expected<void, ngen::Error> checkDraws(const RenderList &list,
                                                                  const RendererConfiguration &configuration,
                                                                  const MaterialStore &materials,
                                                                  const FrameConstants &constants,
                                                                  const StageListId stageList, const std::string &call)
        {
            const std::vector<StageDescription> &stages = stagesOf(configuration, stageList);
            const auto isConfigured = [&stages, stageList](const StageId stage) {
                return stage.list == stageList && stage.index < stages.size();
            };
            const auto notConfigured = [stageList](const StageId stage) {
                return "stage " + std::to_string(stage.index) + " of stage list " + std::to_string(stage.list.index) +
                       ", which is not a configured stage of stage list " + std::to_string(stageList.index);
            };

            const std::span<const DrawItem> items = list.items();
            for (size_t i = 0; i < items.size(); ++i)
            {
                if (!isConfigured(items[i].stage))
                {
                    return invalid(call + "draw item " + std::to_string(i) + " names " + notConfigured(items[i].stage));
                }
                if (items[i].vertexCount == 0)
                {
                    return invalid(call + "draw item " + std::to_string(i) + " has no vertices");
                }
                if (!constants.bytes(items[i].pushConstants))
                {
                    return invalid(call + "draw item " + std::to_string(i) +
                                   " has pushConstants from an earlier frame");
                }
            }

            for (const StageCamera &entry : list.cameras())
            {
                if (!isConfigured(entry.stage))
                {
                    return invalid(call + "a camera is set for " + notConfigured(entry.stage));
                }
            }

            const std::span<const MeshItem> meshes = list.meshes();
            for (size_t i = 0; i < meshes.size(); ++i)
            {
                if (!isConfigured(meshes[i].stage))
                {
                    return invalid(call + "mesh item " + std::to_string(i) + " names " +
                                   notConfigured(meshes[i].stage));
                }
                if (meshes[i].indexCount == 0)
                {
                    return invalid(call + "mesh item " + std::to_string(i) + " has no indices");
                }
                if (cameraOf(list, meshes[i].stage) == nullptr)
                {
                    return invalid(call + "mesh item " + std::to_string(i) + " is in stage \"" +
                                   stages[meshes[i].stage.index].name + "\", which has no camera in the list");
                }
                const MaterialBinding *const material = materials.find(meshes[i].material, stageList);
                if (material == nullptr)
                {
                    return invalid(call + "mesh item " + std::to_string(i) +
                                   (isLive(meshes[i].material, configuration, materials)
                                        ? " has a material that does not name the stage list " + std::to_string(stageList.index)
                                        : " names a material that is not live in the renderer"));
                }
                if (material->vertexLayout != meshes[i].vertexLayout)
                {
                    return invalid(call + "mesh item " + std::to_string(i) +
                                   " has a vertexLayout that is not its material's");
                }
                if (const auto packed = packLightSet(meshes[i].lights, list.lights().size()); !packed)
                {
                    return invalid(call + "mesh item " + std::to_string(i) + " has lights that are not valid: " +
                                   packed.error().message);
                }
            }

            const std::span<const Sprite> sprites = list.sprites();
            for (size_t i = 0; i < sprites.size(); ++i)
            {
                if (!isConfigured(sprites[i].stage))
                {
                    return invalid(call + "sprite " + std::to_string(i) + " names " + notConfigured(sprites[i].stage));
                }
                // Written so a NaN component is rejected too.
                if (!(sprites[i].size[0] > 0) || !(sprites[i].size[1] > 0))
                {
                    return invalid(call + "sprite " + std::to_string(i) + " has a width or height that is not above 0");
                }
            }
            return {};
        }

        // The action's textures are what its stage list, which is configured, draws to. `call` starts the messages.
        [[nodiscard]] std::expected<void, ngen::Error> checkTextures(const RenderToTextureAction &action,
                                                                     const TextureStageList &stageList,
                                                                     const rhi::Device &device,
                                                                     const std::string &call)
        {
            const auto color = device.textureDescription(action.color);
            if (!color)
            {
                return invalid(call + "color is a null or destroyed texture");
            }
            if (!color->renderTarget)
            {
                return invalid(call + "color is not a render target");
            }
            if (rhi::TextureTarget{color->format, color->sampleCount} != stageList.target)
            {
                return invalid(call + "color does not have the format and sampleCount of the target of stage list \"" +
                               stageList.name + "\"");
            }

            if (!std::ranges::any_of(stageList.stages, &StageDescription::depth))
            {
                if (!action.depth.isNull())
                {
                    return invalid(call + "depth is given, but no stage of stage list \"" + stageList.name +
                                   "\" has depth");
                }
                return {};
            }
            const auto depth = device.textureDescription(action.depth);
            if (!depth)
            {
                return invalid(call + "depth is a null or destroyed texture, but stage list \"" + stageList.name +
                               "\" has a stage with depth");
            }
            // Every Depth texture is a render target.
            if (depth->format != rhi::TextureFormat::Depth)
            {
                return invalid(call + "depth is not a Depth texture");
            }
            if (depth->width != color->width || depth->height != color->height ||
                depth->sampleCount != color->sampleCount)
            {
                return invalid(call + "depth does not have color's width, height and sampleCount");
            }
            return {};
        }
    } // namespace

    const std::vector<StageDescription> &stagesOf(const RendererConfiguration &configuration,
                                                  const StageListId stageList)
    {
        return isAction(stageList) ? textureStageList(configuration, stageList).stages : configuration.stages;
    }

    bool isAction(const StageListId stageList)
    {
        return stageList != StageListId{};
    }

    std::string actionName(const size_t index)
    {
        return "action " + std::to_string(index);
    }

    std::expected<void, ngen::Error> checkActions(const std::span<const RenderToTextureAction> actions,
                                                  const RendererConfiguration &configuration,
                                                  const MaterialStore &materials, const FrameConstants &constants,
                                                  const rhi::Device &device)
    {
        for (size_t i = 0; i < actions.size(); ++i)
        {
            const RenderToTextureAction &action = actions[i];
            const std::string call = "render: " + actionName(i) + ": ";
            if (action.stageList == StageListId{} || action.stageList.index > configuration.textureLists.size())
            {
                return invalid(call + "stageList " + std::to_string(action.stageList.index) +
                               " is not a configured texture stage list");
            }
            const TextureStageList &stageList = textureStageList(configuration, action.stageList);
            if (auto valid = checkTextures(action, stageList, device, call); !valid)
            {
                return valid;
            }
            if (auto valid = checkDraws(action.list, configuration, materials, constants, action.stageList, call);
                !valid)
            {
                return valid;
            }
        }
        return {};
    }

    std::expected<void, ngen::Error> checkList(const RenderList &list, const RendererConfiguration &configuration,
                                               const MaterialStore &materials, const FrameConstants &constants,
                                               const StageListId stageList)
    {
        return checkDraws(list, configuration, materials, constants, stageList, "render: ");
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
        // The name of the one pass of a list that draws nothing.
        constexpr std::string_view kClearPassName = "Clear";

        // What the names of the passes of the frame's action of that index start with.
        std::string passPrefix(const size_t action)
        {
            return actionName(action) + ": ";
        }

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
        // `checkList` guarantees `constants` holds every item's push constants.
        void recordItems(rhi::CommandList &commands, const rhi::BindGroupHandle frameGroup,
                         const FrameConstants &constants, const std::span<const DrawItem *const> items)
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
                for (uint32_t binding = 0; binding < kMaxItemVertexBuffers; ++binding)
                {
                    const VertexBufferBinding &vertexBuffer = item->vertexBuffers[binding];
                    if (!vertexBuffer.buffer.isNull())
                    {
                        commands.bindVertexBuffer(binding, vertexBuffer.buffer, vertexBuffer.offset);
                    }
                }
                if (const auto pushed = constants.bytes(item->pushConstants).value(); !pushed.empty())
                {
                    commands.pushConstants(pushed);
                }
                commands.draw(item->vertexCount, item->instanceCount, item->firstVertex, item->firstInstance);
            }
        }

        // Draws the mesh items in order with their materials' pipelines and groups. They track their own bound pipeline
        // and material group, starting unbound, so the first one binds its pipeline even when a draw item left the same
        // one bound: that bind is what the camera group follows, since a draw item's pipeline declares no Pass layout.
        // Binding a pipeline clears every group, so the frame and camera groups are bound after each one, and the
        // material group is bound again.
        // `checkList` guarantees every material is live and names `stageList`, whose pipeline is the one bound, and every
        // light set fits the pool of `poolSize` lights, and nothing destroys a material while the graph runs.
        void recordMeshes(rhi::CommandList &commands, const rhi::BindGroupHandle frameGroup,
                          const rhi::BindGroupHandle cameraGroup, const MaterialStore &materials,
                          const StageListId stageList, const size_t poolSize,
                          const std::span<const MeshItem *const> meshes)
        {
            std::optional<rhi::PipelineHandle> boundPipeline;
            rhi::BindGroupHandle boundGroup; // null while no material group is bound
            for (const MeshItem *mesh : meshes)
            {
                const MaterialBinding &binding = *materials.find(mesh->material, stageList);
                if (!boundPipeline || !(*boundPipeline == binding.pipeline))
                {
                    commands.bindPipeline(binding.pipeline);
                    commands.bindGroup(rhi::BindingSlot::Frame, frameGroup);
                    commands.bindGroup(rhi::BindingSlot::Pass, cameraGroup);
                    boundPipeline = binding.pipeline;
                    boundGroup = {};
                }
                bindMaterialGroup(commands, binding.group, boundGroup);
                commands.bindVertexBuffer(0, mesh->vertexBuffer.buffer, mesh->vertexBuffer.offset);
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

        // The images a frame's lists draw to. Each is imported when it is first asked for, and once, however many lists
        // draw to it: the graph refuses a second import.
        class DrawnImages
        {
        public:
            explicit DrawnImages(RenderGraph &graph) : graph_(graph)
            {
            }

            ResourceId color(const ListDraws &list)
            {
                return isAction(list.stageList) ? importTexture(list.color)
                                                : importOnce(rhi::SwapChainImage{}, rhi::ResourceState::Undefined);
            }

            ResourceId depth(const ListDraws &list)
            {
                return isAction(list.stageList) ? importTexture(list.depth)
                                                : importOnce(rhi::SwapChainDepth{}, rhi::ResourceState::Undefined);
            }

        private:
            struct Imported
            {
                rhi::BarrierTarget target;
                ResourceId id;
            };

            // A texture is in ShaderRead between frames.
            ResourceId importTexture(const rhi::TextureHandle texture)
            {
                return importOnce(texture, rhi::ResourceState::ShaderRead);
            }

            ResourceId importOnce(const rhi::BarrierTarget &target, const rhi::ResourceState state)
            {
                const auto found = std::ranges::find(imported_, target, &Imported::target);
                if (found != imported_.end())
                {
                    return found->id;
                }
                const ResourceId id = graph_.importTarget(target, state);
                imported_.push_back({target, id});
                return id;
            }

            RenderGraph &graph_;
            std::vector<Imported> imported_;
        };
    } // namespace

    GraphLimits graphLimits(const RendererConfiguration &configuration)
    {
        size_t stageCount = 0; // of the longest stage list
        size_t longestName = kClearPassName.size();
        for (uint32_t list = 0; list <= configuration.textureLists.size(); ++list)
        {
            const std::vector<StageDescription> &stages = stagesOf(configuration, StageListId{list});
            stageCount = std::max(stageCount, stages.size());
            for (const StageDescription &stage : stages)
            {
                longestName = std::max(longestName, stage.name.size());
            }
        }

        const size_t lists = configuration.budget.renderLists;
        const size_t passes = lists * stageCount;
        return {.passes = passes,
                .imports = 2 * lists, // a colour and a depth image for each
                // Each pass reads the colour of every earlier list: 0 of them for the first list, 1 for the second, ...
                .reads = stageCount * (lists * (lists - 1) / 2),
                .nameBytes = passes * (passPrefix(lists - 1).size() + longestName)};
    }

    RenderGraph buildFrameGraph(const RendererConfiguration &configuration, const std::span<const ListDraws> lists,
                                const MaterialStore &materials, const FrameConstants &constants)
    {
        // A pass of the main stage list has its stage's index as its order, and the actions' passes come before it: each
        // action takes as many orders as its stage list has stages, ending at -1 for the last.
        int32_t firstOrder = 0;
        for (const ListDraws &list : lists)
        {
            if (isAction(list.stageList))
            {
                firstOrder -= static_cast<int32_t>(list.stages.size());
            }
        }

        RenderGraph graph(graphLimits(configuration));
        DrawnImages images(graph);
        std::vector<ResourceId> drawn; // what the earlier actions drew to, each once
        for (size_t i = 0; i < lists.size(); ++i)
        {
            const ListDraws &list = lists[i];
            const bool toTexture = isAction(list.stageList);
            const std::vector<StageDescription> &stages = stagesOf(configuration, list.stageList);
            const std::string prefix = toTexture ? passPrefix(i) : "";
            const std::array<float, 4> &clearColor =
                toTexture ? textureStageList(configuration, list.stageList).clearColor : configuration.clearColor;

            // Every pass of the list draws to its colour image, and any of its draws may sample what an earlier action
            // drew.
            PassDescription common;
            common.color.target = images.color(list);
            common.reads = drawn;
            std::erase(common.reads, common.color.target);

            bool addedPass = false;
            bool addedDepth = false;
            for (size_t stage = 0; stage < stages.size(); ++stage)
            {
                const StageDraws &draws = list.stages[stage];
                if (draws.items.empty() && draws.meshes.empty() && !list.sprites->hasSprites(stage))
                {
                    continue;
                }
                const bool hasDepth = stages[stage].depth;
                PassDescription pass = common;
                pass.name = prefix + stages[stage].name;
                pass.order = firstOrder + static_cast<int32_t>(stage);
                if (!addedPass)
                {
                    pass.color.clear = clearColor;
                    addedPass = true;
                }
                if (hasDepth)
                {
                    // An action asks for the clear, as an earlier one may have drawn to the same depth.
                    pass.depth = DepthWrite{images.depth(list), 0, toTexture && !addedDepth};
                    addedDepth = true;
                }
                pass.record = [&draws, &list, stage, hasDepth, &materials, &constants](rhi::CommandList &recorder) {
                    recordItems(recorder, list.frameGroup, constants, draws.items);
                    recordMeshes(recorder, list.frameGroup, draws.cameraGroup, materials, list.stageList,
                                 list.lightCount, draws.meshes);
                    list.sprites->record(stage, hasDepth, list.frameGroup, recorder);
                };
                graph.addPass(pass);
            }
            if (!addedPass)
            {
                PassDescription pass = common;
                pass.name = prefix + std::string(kClearPassName);
                pass.order = firstOrder;
                pass.color.clear = clearColor;
                pass.record = [](rhi::CommandList &) {};
                graph.addPass(pass);
            }

            if (toTexture)
            {
                firstOrder += static_cast<int32_t>(stages.size());
                if (std::ranges::find(drawn, common.color.target) == drawn.end())
                {
                    drawn.push_back(common.color.target);
                }
            }
        }
        return graph;
    }
} // namespace ngen::renderer
