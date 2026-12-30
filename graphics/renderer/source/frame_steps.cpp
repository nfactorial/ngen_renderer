// Spec: renderer. Behaviour changes go through it.
#include "frame_steps.h"

#include <algorithm>
#include <array>
#include <charconv>
#include <cstdint>
#include <iterator>
#include <limits>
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

        // Appends "action <index>".
        void appendActionName(std::string &text, const size_t index)
        {
            std::array<char, std::numeric_limits<size_t>::digits10 + 1> digits;
            char *const end = std::to_chars(digits.data(), digits.data() + digits.size(), index).ptr;
            text.append("action ").append(digits.data(), end);
        }

        // What a message about the frame's action of that index starts with, or about the main list for none.
        std::string messageStart(const std::optional<size_t> action)
        {
            return action ? "render: " + actionName(*action) + ": " : "render: ";
        }

        // checkList for the list of the frame's action of that index, or for the main one for none.
        [[nodiscard]] std::expected<void, ngen::Error> checkDraws(const RenderList &list,
                                                                  const RendererConfiguration &configuration,
                                                                  const MaterialStore &materials,
                                                                  const FrameConstants &constants,
                                                                  const StageListId stageList,
                                                                  const std::optional<size_t> action)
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
                    return invalid(messageStart(action) + "draw item " + std::to_string(i) + " names " +
                                   notConfigured(items[i].stage));
                }
                if (items[i].vertexCount == 0)
                {
                    return invalid(messageStart(action) + "draw item " + std::to_string(i) + " has no vertices");
                }
                if (!constants.bytes(items[i].pushConstants))
                {
                    return invalid(messageStart(action) + "draw item " + std::to_string(i) +
                                   " has pushConstants from an earlier frame");
                }
            }

            for (const StageCamera &entry : list.cameras())
            {
                if (!isConfigured(entry.stage))
                {
                    return invalid(messageStart(action) + "a camera is set for " + notConfigured(entry.stage));
                }
            }

            const std::span<const MeshItem> meshes = list.meshes();
            for (size_t i = 0; i < meshes.size(); ++i)
            {
                if (!isConfigured(meshes[i].stage))
                {
                    return invalid(messageStart(action) + "mesh item " + std::to_string(i) + " names " +
                                   notConfigured(meshes[i].stage));
                }
                if (meshes[i].indexCount == 0)
                {
                    return invalid(messageStart(action) + "mesh item " + std::to_string(i) + " has no indices");
                }
                if (cameraOf(list, meshes[i].stage) == nullptr)
                {
                    return invalid(messageStart(action) + "mesh item " + std::to_string(i) + " is in stage \"" +
                                   stages[meshes[i].stage.index].name + "\", which has no camera in the list");
                }
                const MaterialBinding *const material = materials.find(meshes[i].material, stageList);
                if (material == nullptr)
                {
                    return invalid(messageStart(action) + "mesh item " + std::to_string(i) +
                                   (isLive(meshes[i].material, configuration, materials)
                                        ? " has a material that does not name the stage list " +
                                              std::to_string(stageList.index)
                                        : " names a material that is not live in the renderer"));
                }
                if (material->vertexLayout != meshes[i].vertexLayout)
                {
                    return invalid(messageStart(action) + "mesh item " + std::to_string(i) +
                                   " has a vertexLayout that is not its material's");
                }
                if (const auto packed = packLightSet(meshes[i].lights, list.lights().size()); !packed)
                {
                    return invalid(messageStart(action) + "mesh item " + std::to_string(i) +
                                   " has lights that are not valid: " + packed.error().message);
                }
            }

            const std::span<const Sprite> sprites = list.sprites();
            for (size_t i = 0; i < sprites.size(); ++i)
            {
                if (!isConfigured(sprites[i].stage))
                {
                    return invalid(messageStart(action) + "sprite " + std::to_string(i) + " names " +
                                   notConfigured(sprites[i].stage));
                }
                // Written so a NaN component is rejected too.
                if (!(sprites[i].size[0] > 0) || !(sprites[i].size[1] > 0))
                {
                    return invalid(messageStart(action) + "sprite " + std::to_string(i) +
                                   " has a width or height that is not above 0");
                }
            }
            return {};
        }

        // The action's textures are what its stage list, which is configured, draws to. `index` is the action's in the
        // frame.
        [[nodiscard]] std::expected<void, ngen::Error> checkTextures(const RenderToTextureAction &action,
                                                                     const TextureStageList &stageList,
                                                                     const rhi::Device &device,
                                                                     const size_t index)
        {
            const auto color = device.textureDescription(action.color);
            if (!color)
            {
                return invalid(messageStart(index) + "color is a null or destroyed texture");
            }
            if (!color->renderTarget)
            {
                return invalid(messageStart(index) + "color is not a render target");
            }
            if (rhi::TextureTarget{color->format, color->sampleCount} != stageList.target)
            {
                return invalid(messageStart(index) +
                               "color does not have the format and sampleCount of the target of stage list \"" +
                               stageList.name + "\"");
            }

            if (!std::ranges::any_of(stageList.stages, &StageDescription::depth))
            {
                if (!action.depth.isNull())
                {
                    return invalid(messageStart(index) + "depth is given, but no stage of stage list \"" +
                                   stageList.name + "\" has depth");
                }
                return {};
            }
            const auto depth = device.textureDescription(action.depth);
            if (!depth)
            {
                return invalid(messageStart(index) + "depth is a null or destroyed texture, but stage list \"" +
                               stageList.name + "\" has a stage with depth");
            }
            // Every Depth texture is a render target.
            if (depth->format != rhi::TextureFormat::Depth)
            {
                return invalid(messageStart(index) + "depth is not a Depth texture");
            }
            if (depth->width != color->width || depth->height != color->height ||
                depth->sampleCount != color->sampleCount)
            {
                return invalid(messageStart(index) + "depth does not have color's width, height and sampleCount");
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

    size_t mostStages(const RendererConfiguration &configuration)
    {
        size_t most = configuration.stages.size();
        for (const TextureStageList &list : configuration.textureLists)
        {
            most = std::max(most, list.stages.size());
        }
        return most;
    }

    std::string actionName(const size_t index)
    {
        std::string name;
        appendActionName(name, index);
        return name;
    }

    std::expected<void, ngen::Error> checkActions(const std::span<const RenderToTextureAction> actions,
                                                  const RendererConfiguration &configuration,
                                                  const MaterialStore &materials, const FrameConstants &constants,
                                                  const rhi::Device &device)
    {
        for (size_t i = 0; i < actions.size(); ++i)
        {
            const RenderToTextureAction &action = actions[i];
            if (action.stageList == StageListId{} || action.stageList.index > configuration.textureLists.size())
            {
                return invalid(messageStart(i) + "stageList " + std::to_string(action.stageList.index) +
                               " is not a configured texture stage list");
            }
            const TextureStageList &stageList = textureStageList(configuration, action.stageList);
            if (auto valid = checkTextures(action, stageList, device, i); !valid)
            {
                return valid;
            }
            if (auto valid = checkDraws(action.list, configuration, materials, constants, action.stageList, i);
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
        return checkDraws(list, configuration, materials, constants, stageList, std::nullopt);
    }

    namespace
    {
        // Writes the places of the list's draws of one kind to the front of `places`, stage by stage and each stage's
        // in list order, and points each stage's `part` at its own. Returns how many it wrote.
        template <typename Draw>
        size_t placeByStage(const std::span<const Draw> draws, const std::span<uint32_t> places,
                            const std::span<StageDraws> stages, std::span<const uint32_t> StageDraws::*const part)
        {
            // Counted first, in the parts' sizes, for where each stage's places start.
            for (StageDraws &stage : stages)
            {
                stage.*part = {};
            }
            for (const Draw &draw : draws)
            {
                std::span<const uint32_t> &own = stages[draw.stage.index].*part;
                own = places.first(own.size() + 1);
            }
            size_t start = 0;
            for (StageDraws &stage : stages)
            {
                const size_t count = (stage.*part).size();
                stage.*part = places.subspan(start, 0);
                start += count;
            }
            for (uint32_t place = 0; place < draws.size(); ++place)
            {
                std::span<const uint32_t> &own = stages[draws[place].stage.index].*part;
                places[static_cast<size_t>(own.data() - places.data()) + own.size()] = place;
                own = {own.data(), own.size() + 1};
            }
            return draws.size();
        }
    } // namespace

    size_t stageDraws(const RenderList &list, const std::span<uint32_t> places, const std::span<StageDraws> stages)
    {
        const size_t items = placeByStage(list.items(), places, stages, &StageDraws::items);
        const size_t meshes = placeByStage(list.meshes(), places.subspan(items), stages, &StageDraws::meshes);
        for (StageDraws &stage : stages)
        {
            stage.cameraGroup = {};
        }
        return items + meshes;
    }

    namespace
    {
        // The name of the one pass of a list that draws nothing.
        constexpr std::string_view kClearPassName = "Clear";

        // Writes the name of a pass of the frame's action of that index, or of the main list for none, over `name`,
        // which allocates only for one longer than it has room for.
        void writePassName(std::string &name, const std::optional<size_t> action, const std::string_view stage)
        {
            name.clear();
            if (action)
            {
                appendActionName(name, *action);
                name.append(": ");
            }
            name.append(stage);
        }

        // The length of the longest name a pass has in any frame within the configuration's budget.
        size_t longestPassName(const RendererConfiguration &configuration)
        {
            std::string_view longest = kClearPassName;
            for (uint32_t list = 0; list <= configuration.textureLists.size(); ++list)
            {
                for (const StageDescription &stage : stagesOf(configuration, StageListId{list}))
                {
                    if (stage.name.size() > longest.size())
                    {
                        longest = stage.name;
                    }
                }
            }
            std::string name;
            writePassName(name, configuration.budget.renderLists - 1, longest);
            return name.size();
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

        // Draws the stage's draw items in order, binding a pipeline only when it differs from the one bound in this
        // pass. Binding a pipeline clears every group and the push constants, so the frame group is bound after each
        // one, an item's group is bound again, and each item with push constants pushes its own.
        // `checkList` guarantees `constants` holds every item's push constants.
        void recordItems(rhi::CommandList &commands, const ListDraws &list, const StageDraws &draws,
                         const FrameConstants &constants)
        {
            std::optional<rhi::PipelineHandle> bound;
            rhi::BindGroupHandle boundGroup; // null while no material group is bound
            for (const uint32_t place : draws.items)
            {
                const DrawItem &item = list.list->items()[place];
                if (!bound || !(*bound == item.pipeline))
                {
                    commands.bindPipeline(item.pipeline);
                    commands.bindGroup(rhi::BindingSlot::Frame, list.frameGroup);
                    bound = item.pipeline;
                    boundGroup = {};
                }
                bindMaterialGroup(commands, item.group, boundGroup);
                for (uint32_t binding = 0; binding < kMaxItemVertexBuffers; ++binding)
                {
                    const VertexBufferBinding &vertexBuffer = item.vertexBuffers[binding];
                    if (!vertexBuffer.buffer.isNull())
                    {
                        commands.bindVertexBuffer(binding, vertexBuffer.buffer, vertexBuffer.offset);
                    }
                }
                if (const auto pushed = constants.bytes(item.pushConstants).value(); !pushed.empty())
                {
                    commands.pushConstants(pushed);
                }
                commands.draw(item.vertexCount, item.instanceCount, item.firstVertex, item.firstInstance);
            }
        }

        // Draws the stage's mesh items in order with their materials' pipelines and groups. They track their own bound
        // pipeline and material group, starting unbound, so the first one binds its pipeline even when a draw item left
        // the same one bound: that bind is what the camera group follows, since a draw item's pipeline declares no Pass
        // layout.
        // Binding a pipeline clears every group, so the frame and camera groups are bound after each one, and the
        // material group is bound again.
        // `checkList` guarantees every material is live and names the list's stage list, whose pipeline is the one
        // bound, and every light set fits the list's pool, and nothing destroys a material while the graph runs.
        void recordMeshes(rhi::CommandList &commands, const ListDraws &list, const StageDraws &draws,
                          const MaterialStore &materials)
        {
            std::optional<rhi::PipelineHandle> boundPipeline;
            rhi::BindGroupHandle boundGroup; // null while no material group is bound
            for (const uint32_t place : draws.meshes)
            {
                const MeshItem &mesh = list.list->meshes()[place];
                const MaterialBinding &binding = *materials.find(mesh.material, list.stageList);
                if (!boundPipeline || !(*boundPipeline == binding.pipeline))
                {
                    commands.bindPipeline(binding.pipeline);
                    commands.bindGroup(rhi::BindingSlot::Frame, list.frameGroup);
                    commands.bindGroup(rhi::BindingSlot::Pass, draws.cameraGroup);
                    boundPipeline = binding.pipeline;
                    boundGroup = {};
                }
                bindMaterialGroup(commands, binding.group, boundGroup);
                commands.bindVertexBuffer(0, mesh.vertexBuffer.buffer, mesh.vertexBuffer.offset);
                commands.bindIndexBuffer(mesh.indexBuffer.buffer, mesh.indexBuffer.type, mesh.indexBuffer.offset);
                std::array<std::byte, kMeshPushBytes> push;
                const std::span<const std::byte> world = std::as_bytes(std::span(mesh.world));
                const auto lights = packLightSet(mesh.lights, list.lightCount).value();
                std::ranges::copy(world, push.begin());
                std::ranges::copy(lights, push.begin() + world.size());
                commands.pushConstants(push);
                commands.drawIndexed(mesh.indexCount, 1, mesh.firstIndex, mesh.vertexOffset, 0);
            }
        }
    } // namespace

    GraphLimits graphLimits(const RendererConfiguration &configuration)
    {
        const size_t stageCount = mostStages(configuration);
        const size_t lists = configuration.budget.renderLists;
        const size_t passes = lists * stageCount;
        return {.passes = passes,
                .imports = 2 * lists, // a colour and a depth image for each
                // Each pass reads the colour of every earlier list: 0 of them for the first list, 1 for the second, ...
                .reads = stageCount * (lists * (lists - 1) / 2),
                .nameBytes = passes * longestPassName(configuration)};
    }

    FrameGraph::FrameGraph(const RendererConfiguration &configuration) : graph_(graphLimits(configuration))
    {
        const GraphLimits limits = graphLimits(configuration);
        passDraws_.reserve(limits.passes);
        imports_.reserve(limits.imports);
        // Every list but the main one is an action, and a pass reads what the actions before it drew to.
        drawn_.reserve(configuration.budget.renderLists - 1);
        pass_.reads.reserve(configuration.budget.renderLists - 1);
        pass_.name.reserve(longestPassName(configuration));
    }

    // A texture is in ShaderRead between frames.
    ResourceId FrameGraph::importColor(const ListDraws &list)
    {
        return isAction(list.stageList) ? importOnce(list.color, rhi::ResourceState::ShaderRead)
                                        : importOnce(rhi::SwapChainImage{}, rhi::ResourceState::Undefined);
    }

    ResourceId FrameGraph::importDepth(const ListDraws &list)
    {
        return isAction(list.stageList) ? importOnce(list.depth, rhi::ResourceState::ShaderRead)
                                        : importOnce(rhi::SwapChainDepth{}, rhi::ResourceState::Undefined);
    }

    ResourceId FrameGraph::importOnce(const rhi::BarrierTarget &target, const rhi::ResourceState state)
    {
        const auto found = std::ranges::find(imports_, target, &Import::target);
        if (found != imports_.end())
        {
            return found->id;
        }
        const ResourceId id = graph_.importTarget(target, state);
        imports_.push_back({target, id});
        return id;
    }

    RenderGraph &buildFrameGraph(const RendererConfiguration &configuration, const std::span<const ListDraws> lists,
                                 const MaterialStore &materials, const FrameConstants &constants, FrameGraph &frame)
    {
        frame.graph_.clear();
        frame.passDraws_.clear();
        frame.imports_.clear();
        frame.drawn_.clear();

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

        // One description, for its storage. Every member is written for each pass, so none keeps an earlier one's.
        PassDescription &pass = frame.pass_;
        for (size_t i = 0; i < lists.size(); ++i)
        {
            const ListDraws &list = lists[i];
            const bool toTexture = isAction(list.stageList);
            const std::optional<size_t> action = toTexture ? std::optional(i) : std::nullopt;
            const std::vector<StageDescription> &stages = stagesOf(configuration, list.stageList);
            const std::array<float, 4> &clearColor =
                toTexture ? textureStageList(configuration, list.stageList).clearColor : configuration.clearColor;

            // Every pass of the list draws to its colour image, and any of its draws may sample what an earlier action
            // drew.
            const ResourceId color = frame.importColor(list);
            pass.color.target = color;
            pass.reads.clear();
            std::ranges::remove_copy(frame.drawn_, std::back_inserter(pass.reads), color);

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
                writePassName(pass.name, action, stages[stage].name);
                pass.order = firstOrder + static_cast<int32_t>(stage);
                pass.color.clear = addedPass ? std::nullopt : std::optional(clearColor);
                addedPass = true;
                pass.depth.reset();
                if (hasDepth)
                {
                    // An action asks for the clear, as an earlier one may have drawn to the same depth.
                    pass.depth = DepthWrite{frame.importDepth(list), 0, toTexture && !addedDepth};
                    addedDepth = true;
                }
                frame.passDraws_.push_back({&list, stage, hasDepth, &materials, &constants});
                pass.record = [drawn = &frame.passDraws_.back()](rhi::CommandList &recorder) {
                    const ListDraws &from = *drawn->list;
                    const StageDraws &own = from.stages[drawn->stage];
                    recordItems(recorder, from, own, *drawn->constants);
                    recordMeshes(recorder, from, own, *drawn->materials);
                    from.sprites->record(drawn->stage, drawn->depth, from.frameGroup, recorder);
                };
                frame.graph_.addPass(pass);
            }
            if (!addedPass)
            {
                writePassName(pass.name, action, kClearPassName);
                pass.order = firstOrder;
                pass.color.clear = clearColor;
                pass.depth.reset();
                pass.record = [](rhi::CommandList &) {};
                frame.graph_.addPass(pass);
            }

            if (toTexture)
            {
                firstOrder += static_cast<int32_t>(stages.size());
                if (std::ranges::find(frame.drawn_, color) == frame.drawn_.end())
                {
                    frame.drawn_.push_back(color);
                }
            }
        }
        return frame.graph_;
    }
} // namespace ngen::renderer
