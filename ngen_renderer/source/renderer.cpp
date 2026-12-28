// Spec: renderer. Behaviour changes go through it.
#include <ngen/renderer/renderer.h>

#include "device_resources.h"
#include "frame_group.h"
#include "frame_steps.h"
#include "sprite_path.h"

#include <ngen/renderer/render_graph.h>

#include <algorithm>
#include <array>
#include <cstddef>
#include <memory>
#include <optional>
#include <span>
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

        // Records what a render call was given and gives its constants back when the call returns, however it does.
        class RenderScope
        {
        public:
            RenderScope(FrameConstants &constants, FrameUsage &usage) : constants_(constants), usage_(usage)
            {
            }

            RenderScope(const RenderScope &) = delete;
            RenderScope &operator=(const RenderScope &) = delete;

            ~RenderScope()
            {
                usage_.last.pushConstantBytes = constants_.used();
                usage_.most.pushConstantBytes = std::max(usage_.most.pushConstantBytes, constants_.used());
                constants_.nextFrame();
            }

        private:
            FrameConstants &constants_;
            FrameUsage &usage_;
        };

        // What one render list of the frame, an action's or the main one, draws and where. The textures are null for the
        // main one.
        struct ListRequest
        {
            const RenderList *list;
            std::vector<std::byte> lightPool;
            StageListId stageList;
            rhi::TextureHandle color;
            rhi::TextureHandle depth;
        };

        // What is made on the device to draw one render list of the frame.
        struct ListResources
        {
            DeviceResources uniforms; // the frame group, the camera groups and their buffers
            SpriteFrame sprites;
        };

        // Makes what the request's list needs, into `resources`, and gives what it draws. `resources` is empty, and
        // keeps what was made when a step fails. Called after beginFrame. The list has passed checkList, or its action
        // checkActions.
        [[nodiscard]] std::expected<ListDraws, ngen::Error> prepareList(rhi::Device &device, const SpritePath &sprites,
                                                                        const ListRequest &request,
                                                                        const size_t stageCount,
                                                                        ListResources &resources)
        {
            resources.uniforms = DeviceResources(device);
            const RenderList &list = *request.list;
            rhi::SurfaceTransform transform = device.swapChainTransform();
            platform::PixelSize size = device.swapChainWindowSize();
            if (isAction(request.stageList))
            {
                const rhi::TextureDescription color = device.textureDescription(request.color).value();
                transform = rhi::SurfaceTransform::Identity;
                size = {color.width, color.height};
            }

            // A list with nothing to draw binds no pipeline, so it needs no frame group.
            rhi::BindGroupHandle frameGroup;
            if (!list.items().empty() || !list.meshes().empty() || !list.sprites().empty())
            {
                const std::array<float, 4> rotation = frameRotation(transform);
                const std::array<std::span<const std::byte>, 2> blocks{std::as_bytes(std::span(rotation)),
                                                                       std::span<const std::byte>(request.lightPool)};
                auto created = createUniformGroup(device, frameGroupLayout(), blocks, resources.uniforms);
                if (!created)
                {
                    return std::unexpected(std::move(created.error()));
                }
                frameGroup = *created;
            }

            // Draw items and mesh items of each stage, in list order.
            std::vector<StageDraws> stages = stageDraws(list, stageCount);
            for (size_t i = 0; i < stages.size(); ++i)
            {
                if (stages[i].meshes.empty())
                {
                    continue;
                }
                // checkList guarantees a stage with mesh items has a camera.
                const Camera &camera = *cameraOf(list, StageId{static_cast<uint32_t>(i), request.stageList});
                const std::array<float, 36> block = cameraBlock(camera);
                const std::array<std::span<const std::byte>, 1> blocks{std::as_bytes(std::span(block))};
                auto created = createUniformGroup(device, passGroupLayout(), blocks, resources.uniforms);
                if (!created)
                {
                    return std::unexpected(std::move(created.error()));
                }
                stages[i].cameraGroup = *created;
            }

            if (auto prepared = sprites.prepare(list.sprites(), stageCount, size, resources.sprites); !prepared)
            {
                return std::unexpected(std::move(prepared.error()));
            }

            return ListDraws{request.stageList,
                             request.color,
                             request.depth,
                             std::move(stages),
                             &resources.sprites,
                             frameGroup,
                             list.lights().size()};
        }
    } // namespace

    Renderer::Renderer(rhi::Device &device, RendererConfiguration configuration, std::unique_ptr<SpritePath> sprites)
        : device_(&device), configuration_(std::move(configuration)), sprites_(std::move(sprites)),
          materials_(device, frameGroupLayout(), passGroupLayout(), targetsOf(configuration_)),
          constants_(configuration_.budget.pushConstantBytes)
    {
    }

    Renderer::~Renderer() = default;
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
            addOnce(spriteTargets, listTargets[i]);
            if (std::ranges::any_of(stagesOf(configuration, StageListId{i}), &StageDescription::depth))
            {
                addOnce(depthSpriteTargets, listTargets[i]);
            }
        }
        auto sprites = SpritePath::create(device, std::move(spriteTargets), std::move(depthSpriteTargets));
        if (!sprites)
        {
            return std::unexpected(std::move(sprites.error()));
        }
        return std::unique_ptr<Renderer>(new Renderer(
            device, std::move(configuration), std::make_unique<SpritePath>(std::move(*sprites))));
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

    std::expected<FrameResult, ngen::Error> Renderer::render(const RenderList &list,
                                                             const std::span<const RenderToTextureAction> actions)
    {
        // Declared first, so the constants are given back after the graph, which reads them, has run.
        const RenderScope scope(constants_, usage_);

        if (auto valid = checkActions(actions, configuration_, materials_, constants_, *device_); !valid)
        {
            return std::unexpected(std::move(valid.error()));
        }
        if (auto valid = checkList(list, configuration_, materials_, constants_); !valid)
        {
            return std::unexpected(std::move(valid.error()));
        }

        // The render lists in the order they are drawn.
        std::vector<ListRequest> requests;
        requests.reserve(actions.size() + 1);
        for (size_t i = 0; i < actions.size(); ++i)
        {
            const RenderToTextureAction &action = actions[i];
            auto lightPool = packLightPool(action.list.ambient(), action.list.lights());
            if (!lightPool)
            {
                return std::unexpected(makeError(ErrorCode::InvalidArgument, "render: " + actionName(i) + ": " +
                                                                                 lightPool.error().message));
            }
            requests.push_back(
                {&action.list, std::move(*lightPool), action.stageList, action.color, action.depth});
        }
        auto lightPool = packLightPool(list.ambient(), list.lights());
        if (!lightPool)
        {
            return std::unexpected(std::move(lightPool.error()));
        }
        requests.push_back({&list, std::move(*lightPool), {}, {}, {}});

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

        // What is made for the frame lives until render returns, so after endFrame has been called. The graph runs its
        // passes before then too. One entry per request, none of which moves: the draws point to their sprites.
        std::vector<ListResources> resources(requests.size());
        std::vector<ListDraws> lists;
        for (size_t i = 0; i < requests.size(); ++i)
        {
            const size_t stageCount = stagesOf(configuration_, requests[i].stageList).size();
            auto prepared = prepareList(*device_, *sprites_, requests[i], stageCount, resources[i]);
            if (!prepared)
            {
                return endFrameAndFail(std::move(prepared.error()));
            }
            lists.push_back(std::move(*prepared));
        }

        const RenderGraph graph = buildFrameGraph(configuration_, lists, materials_, constants_);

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
