// Spec: renderer. Behaviour changes go through it.
#include <ngen/renderer/renderer.h>

#include "frame_group.h"
#include "sprite_path.h"

#include <ngen/renderer/render_graph.h>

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

    void RenderList::add(Sprite sprite)
    {
        sprites_.push_back(std::move(sprite));
    }

    void RenderList::clear()
    {
        items_.clear();
        sprites_.clear();
    }

    std::span<const DrawItem> RenderList::items() const
    {
        return items_;
    }

    std::span<const Sprite> RenderList::sprites() const
    {
        return sprites_;
    }

    namespace
    {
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
    } // namespace

    Renderer::Renderer(rhi::Device &device, RendererConfiguration configuration, std::unique_ptr<SpritePath> sprites)
        : device_(&device), configuration_(std::move(configuration)), sprites_(std::move(sprites))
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
        auto sprites = SpritePath::create(device);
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

    const RendererConfiguration &Renderer::configuration() const
    {
        return configuration_;
    }

    std::expected<FrameResult, ngen::Error> Renderer::render(const RenderList &list)
    {
        const std::span<const DrawItem> items = list.items();
        const std::span<const Sprite> sprites = list.sprites();
        for (size_t i = 0; i < items.size(); ++i)
        {
            if (items[i].stage.index >= configuration_.stages.size())
            {
                return std::unexpected(makeError(
                    ErrorCode::InvalidArgument, "render: draw item " + std::to_string(i) + " names stage " +
                                                    std::to_string(items[i].stage.index) +
                                                    ", which is not configured"));
            }
            if (items[i].vertexCount == 0)
            {
                return std::unexpected(
                    makeError(ErrorCode::InvalidArgument, "render: draw item " + std::to_string(i) + " has no vertices"));
            }
        }

        for (size_t i = 0; i < sprites.size(); ++i)
        {
            if (sprites[i].stage.index >= configuration_.stages.size())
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
                                                 "render: sprite " + std::to_string(i) + " has a width or height that is not above 0"));
            }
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

        // The frame group, and the sprite buffer and bind groups, live until render returns, so after endFrame has
        // been called. A frame with nothing to draw binds no pipeline, so it needs no frame group.
        std::optional<FrameGroup> frameGroup;
        if (!items.empty() || !sprites.empty())
        {
            auto created = FrameGroup::create(*device_);
            if (!created)
            {
                [[maybe_unused]] const auto closed = device_->endFrame();
                return std::unexpected(std::move(created.error()));
            }
            frameGroup.emplace(std::move(*created));
        }
        const rhi::BindGroupHandle frameGroupHandle = frameGroup ? frameGroup->handle() : rhi::BindGroupHandle{};

        auto spriteFrame = sprites_->prepare(sprites, configuration_.stages.size());
        if (!spriteFrame)
        {
            [[maybe_unused]] const auto closed = device_->endFrame();
            return std::unexpected(std::move(spriteFrame.error()));
        }

        // Items of each stage, in list order. The graph runs its passes before render returns.
        std::vector<std::vector<const DrawItem *>> byStage(configuration_.stages.size());
        for (const DrawItem &item : items)
        {
            byStage[item.stage.index].push_back(&item);
        }

        RenderGraph graph;
        const ResourceId image = graph.importTarget(rhi::SwapChainImage{}, rhi::ResourceState::Undefined);
        bool addedPass = false;
        for (size_t i = 0; i < byStage.size(); ++i)
        {
            if (byStage[i].empty() && !spriteFrame->hasSprites(i))
            {
                continue;
            }
            PassDescription pass;
            pass.name = configuration_.stages[i].name;
            pass.order = static_cast<int32_t>(i);
            pass.color.target = image;
            if (!addedPass)
            {
                pass.color.clear = configuration_.clearColor;
                addedPass = true;
            }
            pass.record = [stageItems = &byStage[i], stage = i, frameGroupHandle,
                           &frameSprites = *spriteFrame](rhi::CommandList &recorder) {
                recordItems(recorder, frameGroupHandle, *stageItems);
                frameSprites.record(stage, frameGroupHandle, recorder);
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
            // Close the frame so the device is not left recording; the execute error is the one reported.
            [[maybe_unused]] const auto closed = device_->endFrame();
            return std::unexpected(std::move(executed.error()));
        }
        if (auto ended = device_->endFrame(); !ended)
        {
            return std::unexpected(std::move(ended.error()));
        }
        return FrameResult::Presented;
    }
} // namespace ngen::renderer
