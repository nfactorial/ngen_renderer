// Spec: renderer. Behaviour changes go through it.
#include <ngen/renderer/renderer.h>

#include "frame_group.h"
#include "frame_steps.h"
#include "frame_uniforms.h"
#include "sprite_path.h"

#include <ngen/renderer/render_graph.h>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <vector>

namespace ngen::renderer
{
    void RenderList::add(const DrawItem &item)
    {
        items_.push_back(item);
    }

    void RenderList::add(const MeshItem &mesh)
    {
        meshes_.push_back(mesh);
    }

    void RenderList::add(const Sprite &sprite)
    {
        sprites_.push_back(sprite);
    }

    void RenderList::setCamera(const StageId stage, const Camera &camera)
    {
        const auto existing =
            std::ranges::find_if(cameras_, [stage](const StageCamera &entry) { return entry.stage == stage; });
        if (existing != cameras_.end())
        {
            existing->camera = camera;
            return;
        }
        cameras_.push_back({stage, camera});
    }

    void RenderList::setAmbient(const std::array<float, 3> &ambient)
    {
        ambient_ = ambient;
    }

    void RenderList::setEv100(const float ev100)
    {
        exposure_ = exposureOf(ev100);
    }

    uint32_t RenderList::addLight(const Light &light)
    {
        lights_.push_back(light);
        return static_cast<uint32_t>(lights_.size() - 1);
    }

    void RenderList::clear()
    {
        items_.clear();
        meshes_.clear();
        cameras_.clear();
        sprites_.clear();
        ambient_ = {};
        exposure_ = 1;
        lights_.clear();
    }

    std::span<const DrawItem> RenderList::items() const
    {
        return items_;
    }

    std::span<const MeshItem> RenderList::meshes() const
    {
        return meshes_;
    }

    std::span<const StageCamera> RenderList::cameras() const
    {
        return cameras_;
    }

    std::span<const Sprite> RenderList::sprites() const
    {
        return sprites_;
    }

    std::array<float, 3> RenderList::ambient() const
    {
        return ambient_;
    }

    float RenderList::exposure() const
    {
        return exposure_;
    }

    std::span<const Light> RenderList::lights() const
    {
        return lights_;
    }

    namespace
    {
        // What each stage list draws to, by its index.
        std::vector<rhi::PipelineTarget> targetsOf(const RendererConfiguration &configuration)
        {
            std::vector<rhi::PipelineTarget> targets{rhi::SwapChainTarget{}};
            for (const TextureStageList &list : configuration.textureLists)
            {
                targets.emplace_back(list.target);
            }
            return targets;
        }

        // An amount added to FrameBudget fails the build here: add it to FrameAmounts, under the same name, then count it
        // in Renderer::render and take its most in mostOf.
        static_assert(sizeof(FrameAmounts) == sizeof(FrameBudget));

        // The most of each amount of the two.
        FrameAmounts mostOf(const FrameAmounts &first, const FrameAmounts &second)
        {
            // These name every member, so an amount added to FrameAmounts fails the build here: take its most below, and
            // count it in Renderer::render.
            const auto &[firstBytes, firstLists, firstSprites, firstDraws] = first;
            const auto &[secondBytes, secondLists, secondSprites, secondDraws] = second;
            return {.pushConstantBytes = std::max(firstBytes, secondBytes),
                    .renderLists = std::max(firstLists, secondLists),
                    .sprites = std::max(firstSprites, secondSprites),
                    .draws = std::max(firstDraws, secondDraws)};
        }

        // Records what a render call was given and gives its constants back when the call returns, however it does.
        class RenderScope
        {
        public:
            // `given`'s pushConstantBytes is read from the constants when the call returns, not from `given`.
            RenderScope(FrameConstants &constants, const FrameAmounts &given, FrameUsage &usage)
                : constants_(constants), given_(given), usage_(usage)
            {
            }

            RenderScope(const RenderScope &) = delete;
            RenderScope &operator=(const RenderScope &) = delete;

            ~RenderScope()
            {
                usage_.last = given_;
                usage_.last.pushConstantBytes = constants_.used();
                usage_.most = mostOf(usage_.most, usage_.last);
                constants_.nextFrame();
            }

        private:
            FrameConstants &constants_;
            FrameAmounts given_;
            FrameUsage &usage_;
        };
    } // namespace

    // What render works a frame out in, allocated once at the size the configuration's budget and stages allow and
    // written again each frame. It refers to the render lists of the frame drawn, so nothing reads it once render has
    // returned.
    struct FrameStorage
    {
        explicit FrameStorage(const RendererConfiguration &configuration)
            : stagesPerList(mostStages(configuration)), places(configuration.budget.draws),
              stages(configuration.budget.renderLists * stagesPerList), lightPools(configuration.budget.renderLists),
              graph(configuration)
        {
            lists.reserve(configuration.budget.renderLists);
        }

        size_t stagesPerList;
        std::vector<uint32_t> places;   // of every list's draw items and mesh items, one list after another
        std::vector<StageDraws> stages; // stagesPerList for each list
        std::vector<std::array<std::byte, kLightPoolBytes>> lightPools; // one for each list
        std::vector<ListDraws> lists;                                   // the frame's, in the order drawn
        FrameGraph graph;
    };

    namespace
    {
        // packLightPool of the list's ambient colour, exposure and lights, its error as it is.
        [[nodiscard]] std::expected<void, ngen::Error> packListPool(const RenderList &list,
                                                                    const std::span<std::byte, kLightPoolBytes> pool)
        {
            return packLightPool(list.ambient(), list.exposure(), list.lights(), pool);
        }

        // Writes the uniforms and the sprites of the frame's lists, in the order drawn, and gives each its stages'
        // draws, its sprites and its frame group. Called after beginFrame. The frame is within the budget, each list
        // has passed checkList, or its action checkActions, and its light pool is packed.
        [[nodiscard]] std::expected<void, ngen::Error> prepareLists(const rhi::Device &device, FrameUniforms &uniforms,
                                                                    SpritePath &sprites,
                                                                    const RendererConfiguration &configuration,
                                                                    FrameStorage &storage)
        {
            // How many places and sprites the lists before this one have taken.
            size_t placesTaken = 0;
            size_t spritesTaken = 0;
            for (size_t index = 0; index < storage.lists.size(); ++index)
            {
                ListDraws &draws = storage.lists[index];
                const RenderList &list = *draws.list;
                rhi::SurfaceTransform transform = device.swapChainTransform();
                platform::PixelSize size = device.swapChainWindowSize();
                if (isAction(draws.stageList))
                {
                    const rhi::TextureDescription color = device.textureDescription(draws.color).value();
                    transform = rhi::SurfaceTransform::Identity;
                    size = {color.width, color.height};
                }

                // A list with nothing to draw binds no pipeline, so it needs no frame group.
                if (!list.items().empty() || !list.meshes().empty() || !list.sprites().empty())
                {
                    auto written = uniforms.writeFrame(index, frameRotation(transform), storage.lightPools[index]);
                    if (!written)
                    {
                        return std::unexpected(std::move(written.error()));
                    }
                    draws.frameGroup = *written;
                }

                const std::span<StageDraws> stages =
                    std::span(storage.stages)
                        .subspan(index * storage.stagesPerList, stagesOf(configuration, draws.stageList).size());
                placesTaken += stageDraws(list, std::span(storage.places).subspan(placesTaken), stages);
                for (size_t i = 0; i < stages.size(); ++i)
                {
                    if (stages[i].meshes.empty())
                    {
                        continue;
                    }
                    // checkList guarantees a stage with mesh items has a camera.
                    const Camera &camera = *cameraOf(list, StageId{static_cast<uint32_t>(i), draws.stageList});
                    auto written = uniforms.writeCamera(index, i, cameraBlock(camera));
                    if (!written)
                    {
                        return std::unexpected(std::move(written.error()));
                    }
                    stages[i].cameraGroup = *written;
                }
                draws.stages = stages;

                auto prepared = sprites.prepare(index, list.sprites(), spritesTaken, size);
                if (!prepared)
                {
                    return std::unexpected(std::move(prepared.error()));
                }
                draws.sprites = *prepared;
                spritesTaken += list.sprites().size();
            }
            return {};
        }
    } // namespace

    Renderer::Renderer(rhi::Device &device, RendererConfiguration configuration, std::unique_ptr<SpritePath> sprites,
                       std::unique_ptr<FrameUniforms> uniforms)
        : device_(&device), configuration_(std::move(configuration)), sprites_(std::move(sprites)),
          uniforms_(std::move(uniforms)),
          materials_(device, frameGroupLayout(), passGroupLayout(), targetsOf(configuration_)),
          constants_(configuration_.budget.pushConstantBytes),
          storage_(std::make_unique<FrameStorage>(configuration_))
    {
    }

    Renderer::~Renderer()
    {
        // Before the materials.
        hook_.reset();
    }

    Renderer::Renderer(Renderer &&) noexcept = default;
    Renderer &Renderer::operator=(Renderer &&) noexcept = default;

    std::expected<std::unique_ptr<Renderer>, ngen::Error> Renderer::create(rhi::Device &device,
                                                                           RendererConfiguration configuration)
    {
        if (auto valid = validate(configuration); !valid)
        {
            return std::unexpected(std::move(valid.error()));
        }
        // Each distinct target of the stage lists, and of those with a stage with depth.
        std::vector<rhi::PipelineTarget> spriteTargets;
        std::vector<rhi::PipelineTarget> depthSpriteTargets;
        const auto addOnce = [](std::vector<rhi::PipelineTarget> &targets, const rhi::PipelineTarget &target) {
            if (std::ranges::find(targets, target) == targets.end())
            {
                targets.push_back(target);
            }
        };
        const std::vector<rhi::PipelineTarget> listTargets = targetsOf(configuration);
        for (uint32_t i = 0; i < listTargets.size(); ++i)
        {
            const std::vector<StageDescription> &stages = stagesOf(configuration, StageListId{i});
            addOnce(spriteTargets, listTargets[i]);
            if (std::ranges::any_of(stages, &StageDescription::depth))
            {
                addOnce(depthSpriteTargets, listTargets[i]);
            }
        }
        auto spriteResources = createSpriteResources(device, std::move(spriteTargets), std::move(depthSpriteTargets),
                                                     configuration.budget);
        if (!spriteResources)
        {
            return std::unexpected(std::move(spriteResources.error()));
        }
        auto uniforms = FrameUniforms::create(device, configuration.budget.renderLists, mostStages(configuration));
        if (!uniforms)
        {
            return std::unexpected(std::move(uniforms.error()));
        }
        // What frames are worked out in is allocated after the device's resources, so that a budget too large for the
        // device is its error.
        auto sprites = std::make_unique<SpritePath>(device, std::move(*spriteResources), configuration.budget);
        return std::unique_ptr<Renderer>(new Renderer(device, std::move(configuration), std::move(sprites),
                                                      std::make_unique<FrameUniforms>(std::move(*uniforms))));
    }

    std::optional<StageListId> Renderer::stageList(const std::string_view name) const
    {
        const auto found = std::ranges::find(configuration_.textureLists, name, &TextureStageList::name);
        if (found == configuration_.textureLists.end())
        {
            return std::nullopt;
        }
        return StageListId{static_cast<uint32_t>(found - configuration_.textureLists.begin()) + 1};
    }

    std::optional<StageId> Renderer::stage(const std::string_view name, const StageListId list) const
    {
        if (list.index > configuration_.textureLists.size())
        {
            return std::nullopt;
        }
        const std::vector<StageDescription> &stages = stagesOf(configuration_, list);
        const auto found = std::ranges::find(stages, name, &StageDescription::name);
        if (found == stages.end())
        {
            return std::nullopt;
        }
        return StageId{static_cast<uint32_t>(found - stages.begin()), list};
    }

    rhi::BindGroupLayout Renderer::frameGroupLayout()
    {
        return ngen::renderer::frameGroupLayout();
    }

    rhi::BindGroupLayout Renderer::passGroupLayout()
    {
        return ngen::renderer::passGroupLayout();
    }

    const RendererConfiguration &Renderer::configuration() const
    {
        return configuration_;
    }

    FrameConstants &Renderer::frameConstants()
    {
        return constants_;
    }

    const FrameConstants &Renderer::frameConstants() const
    {
        return constants_;
    }

    FrameUsage Renderer::usage() const
    {
        return usage_;
    }

    MaterialStore &Renderer::materials()
    {
        return materials_;
    }

    const MaterialStore &Renderer::materials() const
    {
        return materials_;
    }

    void Renderer::setFrameHook(std::unique_ptr<FrameHook> hook)
    {
        hook_ = std::move(hook);
    }

    std::expected<FrameResult, ngen::Error> Renderer::render(const RenderList &list,
                                                             const std::span<const RenderToTextureAction> actions)
    {
        if (hook_ != nullptr)
        {
            hook_->beforeFrame(materials_);
        }

        const size_t listCount = actions.size() + 1;
        size_t spriteCount = list.sprites().size();
        size_t drawCount = list.items().size() + list.meshes().size();
        for (const RenderToTextureAction &action : actions)
        {
            spriteCount += action.list.sprites().size();
            drawCount += action.list.items().size() + action.list.meshes().size();
        }
        // Declared first, so the constants are given back after the graph, which reads them, has run.
        const RenderScope scope(constants_,
                                {.renderLists = static_cast<uint32_t>(listCount),
                                 .sprites = static_cast<uint32_t>(spriteCount),
                                 .draws = static_cast<uint32_t>(drawCount)},
                                usage_);

        if (listCount > configuration_.budget.renderLists)
        {
            return std::unexpected(makeError(
                ErrorCode::InvalidArgument,
                "render: the frame has " + std::to_string(listCount) +
                    " render lists, the main one and each action's, above the budget's renderLists of " +
                    std::to_string(configuration_.budget.renderLists)));
        }
        if (spriteCount > configuration_.budget.sprites)
        {
            return std::unexpected(makeError(ErrorCode::InvalidArgument,
                                             "render: the frame has " + std::to_string(spriteCount) +
                                                 " sprites, over all its render lists, above the budget's sprites of " +
                                                 std::to_string(configuration_.budget.sprites)));
        }
        if (drawCount > configuration_.budget.draws)
        {
            return std::unexpected(makeError(
                ErrorCode::InvalidArgument,
                "render: the frame has " + std::to_string(drawCount) +
                    " draw items and mesh items, over all its render lists, above the budget's draws of " +
                    std::to_string(configuration_.budget.draws)));
        }
        if (auto valid = checkActions(actions, configuration_, materials_, constants_, *device_); !valid)
        {
            return std::unexpected(std::move(valid.error()));
        }
        if (auto valid = checkList(list, configuration_, materials_, constants_); !valid)
        {
            return std::unexpected(std::move(valid.error()));
        }

        // The render lists in the order they are drawn, each with its light pool packed. prepareLists gives them the
        // rest.
        std::vector<ListDraws> &lists = storage_->lists;
        lists.clear();
        for (size_t i = 0; i < actions.size(); ++i)
        {
            const RenderToTextureAction &action = actions[i];
            if (auto packed = packListPool(action.list, storage_->lightPools[i]); !packed)
            {
                return std::unexpected(makeError(ErrorCode::InvalidArgument, "render: " + actionName(i) + ": " +
                                                                                 packed.error().message));
            }
            lists.push_back({.stageList = action.stageList,
                             .color = action.color,
                             .depth = action.depth,
                             .list = &action.list,
                             .lightCount = action.list.lights().size()});
        }
        if (auto packed = packListPool(list, storage_->lightPools[actions.size()]); !packed)
        {
            return std::unexpected(std::move(packed.error()));
        }
        lists.push_back({.list = &list, .lightCount = list.lights().size()});

        auto frame = device_->beginFrame();
        if (!frame)
        {
            return std::unexpected(std::move(frame.error()));
        }
        rhi::CommandList *const commands = *frame;
        if (commands == nullptr)
        {
            return FrameResult::Skipped;
        }

        // Closes the frame so the device is not left recording, and returns the error that stopped it.
        const auto endFrameAndFail = [this](ngen::Error error) -> std::expected<FrameResult, ngen::Error> {
            [[maybe_unused]] const auto closed = device_->endFrame();
            return std::unexpected(std::move(error));
        };

        // Before any list is prepared, so that none binds a group over a texture the game has destroyed.
        if (spriteCount > 0)
        {
            sprites_->releaseDeadGroups();
        }
        if (auto prepared = prepareLists(*device_, *uniforms_, *sprites_, configuration_, *storage_); !prepared)
        {
            return endFrameAndFail(std::move(prepared.error()));
        }

        RenderGraph &graph = buildFrameGraph(configuration_, lists, materials_, constants_, storage_->graph);

        if (auto executed = graph.execute(*commands); !executed)
        {
            // The execute error is the one reported.
            return endFrameAndFail(std::move(executed.error()));
        }
        if (auto ended = device_->endFrame(); !ended)
        {
            return std::unexpected(std::move(ended.error()));
        }
        return FrameResult::Presented;
    }
} // namespace ngen::renderer
