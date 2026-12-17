// Spec: renderer. Behaviour changes go through it.
#include <ngen/renderer/renderer.h>

#include "frame_group.h"
#include "frame_steps.h"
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
        if (auto valid = checkList(list, configuration_, materials_); !valid)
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
        std::vector<StageDraws> stages = stageDraws(list, configuration_.stages.size());

        std::vector<UniformGroup> cameraGroups;
        for (size_t i = 0; i < stages.size(); ++i)
        {
            if (stages[i].meshes.empty())
            {
                continue;
            }
            // checkList guarantees a stage with mesh items has a camera. The block is view then projection, copied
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

        const RenderGraph graph = buildFrameGraph(configuration_, stages, *spriteFrame, frameGroupHandle, materials_,
                                                  list.lights().size());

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
