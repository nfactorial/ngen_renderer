// Spec: renderer. Behaviour changes go through it.
#include <ngen/renderer/renderer.h>

#include "frame_group.h"
#include "sprite_path.h"

#include <ngen/renderer/render_graph.h>

#include <algorithm>
#include <array>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <vector>

namespace ngen::renderer
{
    void RenderList::add(DrawItem item)
    {
        items_.push_back(std::move(item));
    }

    void RenderList::add(MeshItem mesh)
    {
        meshes_.push_back(std::move(mesh));
    }

    void RenderList::add(Sprite sprite)
    {
        sprites_.push_back(std::move(sprite));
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
        // What one stage's pass draws besides its sprites: its draw items and mesh items in list order, and the camera
        // group its mesh items bind (null when it has none).
        struct StageDraws
        {
            std::vector<const DrawItem *> items;
            std::vector<const MeshItem *> meshes;
            rhi::BindGroupHandle cameraGroup;
        };

        // The stage's camera in the list, or null when it has none.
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

        // The forward shader's push constants: a mesh's world matrix then its packed light set.
        constexpr size_t kMeshPushBytes = sizeof(Matrix4) + kLightSetBytes;

        // The camera's world position, -Rᵀ·t with w = 1 (R the view's upper-left 3 x 3, t its translation): a view is
        // rigid, so the inverse of R is its transpose.
        // `view` is column-major, so element (row r, column c) is at c * 4 + r and the translation is 12 to 14.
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

        // Checks every draw item, camera, mesh item and sprite, in that order, against the configured stages, and each
        // mesh item's material and light set against the renderer's store and the list's pool.
        [[nodiscard]] std::expected<void, ngen::Error> validateList(const RenderList &list,
                                                                    const RendererConfiguration &configuration,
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
                if (materials.find(meshes[i].material) == nullptr)
                {
                    return std::unexpected(makeError(ErrorCode::InvalidArgument,
                                                     "render: mesh item " + std::to_string(i) +
                                                         " names a material that is not live in the renderer"));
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

        // Draws the items in order, binding a pipeline only when it differs from the one bound in this pass. Binding a
        // pipeline clears every group, so the frame group is bound after each one.
        void recordItems(rhi::CommandList &commands, const rhi::BindGroupHandle frameGroup,
                         const std::span<const DrawItem *const> items)
        {
            std::optional<rhi::PipelineHandle> bound;
            for (const DrawItem *item : items)
            {
                if (!bound || !(*bound == item->pipeline))
                {
                    commands.bindPipeline(item->pipeline);
                    commands.bindGroup(rhi::BindingSlot::Frame, frameGroup);
                    bound = item->pipeline;
                }
                for (const VertexBufferBinding &vertexBuffer : item->vertexBuffers)
                {
                    commands.bindVertexBuffer(vertexBuffer.binding, vertexBuffer.buffer, vertexBuffer.offset);
                }
                commands.draw(item->vertexCount, item->instanceCount, item->firstVertex, item->firstInstance);
            }
        }

        // Draws the mesh items in order with their materials' pipelines and groups. They track their own bound
        // material, starting unbound, so the first one binds its pipeline even when a draw item left the same one
        // bound: that bind is what the camera group follows, since a draw item's pipeline declares no Pass layout.
        // Binding a pipeline clears every group, so the frame, camera and material groups are bound after each one.
        // Validation guarantees every material is live and every light set fits the pool of `poolSize` lights, and
        // nothing destroys a material while the graph runs.
        void recordMeshes(rhi::CommandList &commands, const rhi::BindGroupHandle frameGroup,
                          const rhi::BindGroupHandle cameraGroup, const MaterialStore &materials,
                          const size_t poolSize, const std::span<const MeshItem *const> meshes)
        {
            std::optional<MaterialHandle> bound;
            for (const MeshItem *mesh : meshes)
            {
                if (!bound || !(*bound == mesh->material))
                {
                    const MaterialBinding &binding = *materials.find(mesh->material);
                    commands.bindPipeline(binding.pipeline);
                    commands.bindGroup(rhi::BindingSlot::Frame, frameGroup);
                    commands.bindGroup(rhi::BindingSlot::Pass, cameraGroup);
                    if (!binding.group.isNull())
                    {
                        commands.bindGroup(rhi::BindingSlot::Material, binding.group);
                    }
                    bound = mesh->material;
                }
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

    Renderer::Renderer(rhi::Device &device, RendererConfiguration configuration, std::unique_ptr<SpritePath> sprites)
        : device_(&device), configuration_(std::move(configuration)), sprites_(std::move(sprites)),
          materials_(device, frameGroupLayout(), passGroupLayout())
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
        const bool anyDepth = std::ranges::any_of(configuration.stages,
                                                  [](const StageDescription &stage) { return stage.depth; });
        auto sprites = SpritePath::create(device, anyDepth);
        if (!sprites)
        {
            return std::unexpected(std::move(sprites.error()));
        }
        return std::unique_ptr<Renderer>(new Renderer(
            device, std::move(configuration), std::make_unique<SpritePath>(std::move(*sprites))));
    }

    std::optional<StageId> Renderer::stage(const std::string_view name) const
    {
        for (size_t i = 0; i < configuration_.stages.size(); ++i)
        {
            if (configuration_.stages[i].name == name)
            {
                return StageId{static_cast<uint32_t>(i)};
            }
        }
        return std::nullopt;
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

    MaterialStore &Renderer::materials()
    {
        return materials_;
    }

    const MaterialStore &Renderer::materials() const
    {
        return materials_;
    }

    std::expected<FrameResult, ngen::Error> Renderer::render(const RenderList &list)
    {
        if (auto valid = validateList(list, configuration_, materials_); !valid)
        {
            return std::unexpected(std::move(valid.error()));
        }

        auto lightPool = packLightPool(list.ambient(), list.lights());
        if (!lightPool)
        {
            return std::unexpected(std::move(lightPool.error()));
        }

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

        // The frame group, the camera groups, and the sprite buffer and bind groups live until render returns, so
        // after endFrame has been called. A frame with nothing to draw binds no pipeline, so it needs no frame group.
        std::optional<UniformGroup> frameGroup;
        if (!list.items().empty() || !list.meshes().empty() || !list.sprites().empty())
        {
            const std::array<float, 4> rotation = frameRotation(device_->swapChainTransform());
            const std::array<std::span<const std::byte>, 2> blocks{std::as_bytes(std::span(rotation)),
                                                                   std::span<const std::byte>(*lightPool)};
            auto created = UniformGroup::create(*device_, frameGroupLayout(), blocks);
            if (!created)
            {
                return endFrameAndFail(std::move(created.error()));
            }
            frameGroup.emplace(std::move(*created));
        }
        const rhi::BindGroupHandle frameGroupHandle = frameGroup ? frameGroup->handle() : rhi::BindGroupHandle{};

        // Draw items and mesh items of each stage, in list order. The graph runs its passes before render returns.
        std::vector<StageDraws> stages(configuration_.stages.size());
        for (const DrawItem &item : list.items())
        {
            stages[item.stage.index].items.push_back(&item);
        }
        for (const MeshItem &mesh : list.meshes())
        {
            stages[mesh.stage.index].meshes.push_back(&mesh);
        }

        std::vector<UniformGroup> cameraGroups;
        for (size_t i = 0; i < stages.size(); ++i)
        {
            if (stages[i].meshes.empty())
            {
                continue;
            }
            // Validation guarantees a stage with mesh items has a camera. The block is view then projection, copied
            // as they are, then the camera's world position.
            const Camera &camera = *cameraOf(list, StageId{static_cast<uint32_t>(i)});
            std::array<float, 36> block{};
            std::ranges::copy(camera.view, block.begin());
            std::ranges::copy(camera.projection, block.begin() + camera.view.size());
            std::ranges::copy(cameraPosition(camera.view), block.begin() + camera.view.size() * 2);
            const std::array<std::span<const std::byte>, 1> blocks{std::as_bytes(std::span(block))};
            auto created = UniformGroup::create(*device_, passGroupLayout(), blocks);
            if (!created)
            {
                return endFrameAndFail(std::move(created.error()));
            }
            stages[i].cameraGroup = created->handle();
            cameraGroups.push_back(std::move(*created));
        }

        auto spriteFrame = sprites_->prepare(list.sprites(), configuration_.stages.size());
        if (!spriteFrame)
        {
            return endFrameAndFail(std::move(spriteFrame.error()));
        }

        RenderGraph graph;
        const ResourceId image = graph.importTarget(rhi::SwapChainImage{}, rhi::ResourceState::Undefined);
        std::optional<ResourceId> depthImage; // imported once, by the first pass with depth
        bool addedPass = false;
        for (size_t i = 0; i < stages.size(); ++i)
        {
            const StageDraws &draws = stages[i];
            if (draws.items.empty() && draws.meshes.empty() && !spriteFrame->hasSprites(i))
            {
                continue;
            }
            const bool hasDepth = configuration_.stages[i].depth;
            PassDescription pass;
            pass.name = configuration_.stages[i].name;
            pass.order = static_cast<int32_t>(i);
            pass.color.target = image;
            if (!addedPass)
            {
                pass.color.clear = configuration_.clearColor;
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
            pass.record = [&draws, stage = i, hasDepth, frameGroupHandle, &materials = materials_,
                           poolSize = list.lights().size(), &frameSprites = *spriteFrame](rhi::CommandList &recorder) {
                recordItems(recorder, frameGroupHandle, draws.items);
                recordMeshes(recorder, frameGroupHandle, draws.cameraGroup, materials, poolSize, draws.meshes);
                frameSprites.record(stage, hasDepth, frameGroupHandle, recorder);
            };
            graph.addPass(std::move(pass));
        }
        if (!addedPass)
        {
            PassDescription pass;
            pass.name = "Clear";
            pass.color = {image, configuration_.clearColor};
            pass.record = [](rhi::CommandList &) {};
            graph.addPass(std::move(pass));
        }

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
