// Spec: rhi-fake. Behaviour changes go through it.
#include <ngen/rhi/fake_device.h>

#include <ngen/rhi/binding_state.h>
#include <ngen/rhi/command_state.h>

#include <algorithm>
#include <optional>
#include <string>
#include <utility>
#include <variant>

namespace ngen::rhi
{
    // Answers for a FakeDevice's handle pools.
    class FakeResourceLiveness final : public ResourceLiveness
    {
    public:
        explicit FakeResourceLiveness(const FakeDevice &device) : device_(device)
        {
        }

        [[nodiscard]] bool isLive(const BufferHandle buffer) const override
        {
            return device_.buffers_.get(buffer) != nullptr;
        }

        [[nodiscard]] bool isLive(const TextureHandle texture) const override
        {
            return device_.textures_.get(texture) != nullptr;
        }

        [[nodiscard]] bool isLive(const SamplerHandle sampler) const override
        {
            return device_.samplers_.get(sampler) != nullptr;
        }

    private:
        const FakeDevice &device_;
    };

    // Records its calls as RecordedCommand values, after checking them with a CommandState and their handles.
    class FakeCommandList final : public CommandList
    {
    public:
        explicit FakeCommandList(FakeDevice &device) : device_(device)
        {
        }

        void begin()
        {
            commands_.clear();
            state_.beginFrame();
        }

        // Hands over the recorded commands; reports a rendering pass left open. The image's move to Present is
        // not recorded.
        std::vector<RecordedCommand> finish()
        {
            if (const CommandState::FrameEnd end = state_.endFrame(); end.openPass)
            {
                device_.report(Severity::Error, end.openPass->message);
            }
            return std::move(commands_);
        }

        // Ends the frame without handing over its commands or reporting anything, for an endFrame that fails.
        void discard()
        {
            commands_.clear();
            state_.abandonFrame();
        }

        void barrier(const Barrier &barrier) override
        {
            if (!passes(state_.barrier(barrier)))
            {
                return;
            }
            commands_.push_back(barrier);
        }

        void beginRendering(const ColorTarget &target, const DepthTarget *const depth) override
        {
            const auto pass = state_.checkBeginRendering(depth);
            if (!pass)
            {
                device_.report(Severity::Error, pass.error().message);
                return;
            }
            // The images' own moves to their attachment states are recorded as the barriers they stand for.
            if (pass->color)
            {
                commands_.push_back(*pass->color);
            }
            if (pass->depth)
            {
                commands_.push_back(*pass->depth);
            }
            state_.beginRendering(*pass, depth != nullptr);
            commands_.push_back(BeginRenderingCommand{
                target, depth != nullptr ? std::optional<DepthTarget>(*depth) : std::nullopt});
        }

        void endRendering() override
        {
            if (!passes(state_.endRendering()))
            {
                return;
            }
            commands_.push_back(EndRenderingCommand{});
        }

        void setViewport(const float x, const float y, const float width, const float height, const float minDepth,
                         const float maxDepth) override
        {
            if (!passes(state_.require("setViewport", false)))
            {
                return;
            }
            commands_.push_back(SetViewportCommand{x, y, width, height, minDepth, maxDepth});
        }

        void setScissor(const int32_t x, const int32_t y, const uint32_t width, const uint32_t height) override
        {
            if (!passes(state_.setScissor(x, y)))
            {
                return;
            }
            commands_.push_back(SetScissorCommand{x, y, width, height});
        }

        void bindPipeline(const PipelineHandle pipeline) override
        {
            if (!passes(state_.require("bindPipeline", true)))
            {
                return;
            }
            const GraphicsPipelineDescription *const target = device_.pipelines_.get(pipeline);
            if (target == nullptr)
            {
                device_.report(Severity::Error, "bindPipeline: the pipeline handle is null or stale");
                return;
            }
            if (!passes(state_.bindings().bindPipeline(*target)))
            {
                return;
            }
            commands_.push_back(BindPipelineCommand{pipeline});
        }

        void bindVertexBuffer(const uint32_t binding, const BufferHandle buffer, const uint64_t offset) override
        {
            if (!passes(state_.require("bindVertexBuffer", true)))
            {
                return;
            }
            const FakeDevice::FakeBuffer *const target = device_.buffers_.get(buffer);
            if (target == nullptr)
            {
                device_.report(Severity::Error, "bindVertexBuffer: the buffer handle is null or stale");
                return;
            }
            if (!passes(state_.bindings().bindVertexBuffer(binding, target->usage, target->size, offset)))
            {
                return;
            }
            commands_.push_back(BindVertexBufferCommand{binding, buffer, offset});
        }

        void bindIndexBuffer(const BufferHandle buffer, const IndexType type, const uint64_t offset) override
        {
            if (!passes(state_.require("bindIndexBuffer", true)))
            {
                return;
            }
            const FakeDevice::FakeBuffer *const target = device_.buffers_.get(buffer);
            if (target == nullptr)
            {
                device_.report(Severity::Error, "bindIndexBuffer: the buffer handle is null or stale");
                return;
            }
            if (!passes(state_.bindings().bindIndexBuffer(target->usage, target->size, type, offset)))
            {
                return;
            }
            commands_.push_back(BindIndexBufferCommand{buffer, type, offset});
        }

        void bindGroup(const BindingSlot slot, const BindGroupHandle group) override
        {
            if (!passes(state_.require("bindGroup", true)) ||
                !passes(state_.bindings().bindGroup(slot, device_.bindGroups_.get(group), FakeResourceLiveness(device_))))
            {
                return;
            }
            commands_.push_back(BindGroupCommand{slot, group});
        }

        void pushConstants(const std::span<const std::byte> data) override
        {
            if (!passes(state_.require("pushConstants", true)) || !passes(state_.bindings().pushConstants(data.size())))
            {
                return;
            }
            commands_.push_back(PushConstantsCommand{std::vector<std::byte>(data.begin(), data.end())});
        }

        void draw(const uint32_t vertexCount, const uint32_t instanceCount, const uint32_t firstVertex,
                  const uint32_t firstInstance) override
        {
            if (!passes(state_.require("draw", true)) ||
                !passes(state_.bindings().draw(vertexCount, instanceCount, firstVertex, firstInstance)))
            {
                return;
            }
            commands_.push_back(DrawCommand{vertexCount, instanceCount, firstVertex, firstInstance});
        }

        void drawIndexed(const uint32_t indexCount, const uint32_t instanceCount, const uint32_t firstIndex,
                         const int32_t vertexOffset, const uint32_t firstInstance) override
        {
            if (!passes(state_.require("drawIndexed", true)) ||
                !passes(state_.bindings().drawIndexed(indexCount, instanceCount, firstIndex, firstInstance)))
            {
                return;
            }
            commands_.push_back(DrawIndexedCommand{indexCount, instanceCount, firstIndex, vertexOffset, firstInstance});
        }

    private:
        // Whether the check passed; when it did not, its message goes to the sink.
        bool passes(const std::expected<void, ngen::Error> &check) const
        {
            if (check)
            {
                return true;
            }
            device_.report(Severity::Error, check.error().message);
            return false;
        }

        FakeDevice &device_;
        std::vector<RecordedCommand> commands_;
        CommandState state_;
    };

    namespace
    {
        std::unexpected<ngen::Error> invalid(std::string message)
        {
            return std::unexpected(ngen::makeError(ngen::ErrorCode::InvalidArgument, std::move(message)));
        }

        constexpr uint32_t kBufferOffsetAlignment = 256;

        // The range of a buffer a bind group entry's resource binds; none for a resource that is no buffer. A size of
        // 0 stands for the whole of a BufferHandle's buffer, as validate refuses an empty range. One overload per
        // alternative of BoundResource.
        std::optional<BufferRange> boundRange(const BufferHandle buffer)
        {
            return BufferRange{buffer, 0, 0};
        }

        std::optional<BufferRange> boundRange(const BufferRange &range)
        {
            return range;
        }

        std::optional<BufferRange> boundRange(const TexelBuffer &texels)
        {
            return texels.range;
        }

        std::optional<BufferRange> boundRange(const TextureHandle)
        {
            return std::nullopt;
        }

        std::optional<BufferRange> boundRange(const SamplerHandle)
        {
            return std::nullopt;
        }
    } // namespace

    FakeDevice::FakeDevice(DeviceDescription description)
        : sink_(std::move(description.messageSink)), sampleCount_(description.sampleCount),
          pipelineCache_(std::move(description.pipelineCache)), commandList_(std::make_unique<FakeCommandList>(*this))
    {
        if (!sink_)
        {
            sink_ = makeDefaultMessageSink();
        }
    }

    FakeDevice::~FakeDevice() = default;

    void FakeDevice::report(const Severity severity, const std::string_view message) const
    {
        sink_(severity, message);
    }

    std::expected<BufferHandle, ngen::Error> FakeDevice::createBuffer(const BufferDescription &description)
    {
        if (auto valid = validate(description); !valid)
        {
            return std::unexpected(std::move(valid.error()));
        }
        return buffers_.insert(FakeBuffer{description.size, description.usage});
    }

    std::expected<void, ngen::Error> FakeDevice::writeBuffer(const BufferHandle buffer, const uint64_t offset,
                                                             const std::span<const std::byte> data)
    {
        FakeBuffer *const target = buffers_.get(buffer);
        if (target == nullptr)
        {
            return invalid("writeBuffer: the buffer handle is null or stale");
        }
        if (offset > target->size || data.size() > target->size - offset)
        {
            return invalid("writeBuffer: the range offset + size is past the end of the buffer");
        }
        return {};
    }

    std::expected<ShaderHandle, ngen::Error> FakeDevice::createShader(const ShaderDescription &description)
    {
        if (auto valid = validate(description); !valid)
        {
            return std::unexpected(std::move(valid.error()));
        }
        return shaders_.insert(FakeShader{std::vector<std::byte>(description.bytecode.begin(), description.bytecode.end())});
    }

    std::expected<PipelineHandle, ngen::Error> FakeDevice::createPipeline(const GraphicsPipelineDescription &description)
    {
        if (auto valid = validate(description); !valid)
        {
            return std::unexpected(std::move(valid.error()));
        }
        if (shaders_.get(description.vertex.shader) == nullptr)
        {
            return invalid("GraphicsPipelineDescription.vertex.shader is a null or stale handle");
        }
        if (shaders_.get(description.fragment.shader) == nullptr)
        {
            return invalid("GraphicsPipelineDescription.fragment.shader is a null or stale handle");
        }
        return pipelines_.insert(description);
    }

    std::expected<TextureHandle, ngen::Error> FakeDevice::createTexture(const TextureDescription &description)
    {
        if (auto valid = validate(description); !valid)
        {
            return std::unexpected(std::move(valid.error()));
        }
        return textures_.insert(description);
    }

    std::expected<void, ngen::Error> FakeDevice::writeTexture(const TextureHandle texture,
                                                              const std::span<const std::byte> pixels)
    {
        const TextureDescription *const target = textures_.get(texture);
        if (target == nullptr)
        {
            return invalid("writeTexture: the texture handle is null or stale");
        }
        const uint64_t expected = textureBytes(*target);
        if (pixels.size() != expected)
        {
            return invalid("writeTexture: pixels is " + std::to_string(pixels.size()) +
                           " bytes, but the texture's textureBytes is " + std::to_string(expected));
        }
        // Like the GPU wait: every submitted frame is finished once the pixels are in.
        completeFrames();
        return {};
    }

    std::expected<SamplerHandle, ngen::Error> FakeDevice::createSampler(const SamplerDescription &description)
    {
        return samplers_.insert(description);
    }

    std::expected<BindGroupHandle, ngen::Error> FakeDevice::createBindGroup(const BindGroupDescription &description)
    {
        if (auto valid = validate(description); !valid)
        {
            return std::unexpected(std::move(valid.error()));
        }
        for (const BindGroupEntry &entry : description.entries)
        {
            if (!isLive(FakeResourceLiveness(*this), entry))
            {
                return invalid("BindGroupDescription.entries: binding " + std::to_string(entry.binding) +
                               " names a null or stale handle");
            }
            // validate has found the entry's binding in the layout.
            const auto binding =
                std::ranges::find(description.layout.bindings, entry.binding, &LayoutBinding::binding);
            if (const TextureHandle *const texture = std::get_if<TextureHandle>(&entry.resource))
            {
                if (auto fits = validate(*textures_.get(*texture), *binding); !fits)
                {
                    return std::unexpected(std::move(fits.error()));
                }
            }
            std::optional<BufferRange> range =
                std::visit([](const auto &resource) { return boundRange(resource); }, entry.resource);
            if (!range)
            {
                continue;
            }
            const FakeBuffer &target = *buffers_.get(range->buffer);
            if (range->size == 0)
            {
                range->size = target.size;
            }
            if (auto inside = validate(*range, *binding, target.usage, target.size, kBufferOffsetAlignment); !inside)
            {
                return std::unexpected(std::move(inside.error()));
            }
        }
        return bindGroups_.insert(description);
    }

    void FakeDevice::destroy(const BufferHandle buffer)
    {
        buffers_.retire(buffer, framesBegun_);
    }

    void FakeDevice::destroy(const ShaderHandle shader)
    {
        shaders_.retire(shader, framesBegun_);
    }

    void FakeDevice::destroy(const PipelineHandle pipeline)
    {
        pipelines_.retire(pipeline, framesBegun_);
    }

    void FakeDevice::destroy(const TextureHandle texture)
    {
        textures_.retire(texture, framesBegun_);
    }

    void FakeDevice::destroy(const SamplerHandle sampler)
    {
        samplers_.retire(sampler, framesBegun_);
    }

    void FakeDevice::destroy(const BindGroupHandle group)
    {
        bindGroups_.retire(group, framesBegun_);
    }

    std::expected<void, ngen::Error> FakeDevice::attachWindow(const ngen::platform::NativeWindow &,
                                                              const ngen::platform::PixelSize size)
    {
        if (attached_)
        {
            return invalid("attachWindow: the device already has a swap chain");
        }
        attached_ = true;
        suspended_ = false;
        size_ = size;
        pendingSize_.reset();
        return {};
    }

    void FakeDevice::onResized(const ngen::platform::PixelSize size)
    {
        if (attached_ && !suspended_)
        {
            pendingSize_ = size;
        }
    }

    void FakeDevice::onSuspended()
    {
        if (!attached_)
        {
            return;
        }
        if (recording_)
        {
            // The frame being recorded still uses the swap chain; it is suspended once the frame ends.
            suspendAfterFrame_ = true;
            return;
        }
        suspended_ = true;
    }

    std::expected<void, ngen::Error> FakeDevice::onResumed(const ngen::platform::NativeWindow &,
                                                           const ngen::platform::PixelSize size)
    {
        if (!attached_)
        {
            return invalid("onResumed: no window is attached");
        }
        if (recording_)
        {
            report(Severity::Error, "onResumed: called while a frame is being recorded");
            return invalid("onResumed: called while a frame is being recorded");
        }
        suspended_ = false;
        size_ = size;
        pendingSize_.reset();
        return {};
    }

    std::expected<CommandList *, ngen::Error> FakeDevice::beginFrame()
    {
        if (failBeginFrame_.has_value())
        {
            return std::unexpected(std::exchange(failBeginFrame_, std::nullopt).value());
        }
        if (recording_)
        {
            report(Severity::Error, "beginFrame: a frame is already being recorded");
            return invalid("beginFrame: a frame is already being recorded");
        }

        freeFinishedResources();

        if (attached_ && !suspended_ && pendingSize_.has_value())
        {
            size_ = *pendingSize_;
            pendingSize_.reset();
        }
        if (attached_ && !suspended_)
        {
            transform_ = surfaceTransform_;
        }
        if (!attached_ || suspended_ || size_.width == 0 || size_.height == 0)
        {
            return nullptr;
        }

        // No frame slot is free: the oldest frame finishes.
        if (framesBegun_ - framesFinished_ >= kMaxFramesInFlight)
        {
            ++framesFinished_;
            freeFinishedResources();
        }

        ++framesBegun_;
        recording_ = true;
        commandList_->begin();
        return commandList_.get();
    }

    std::expected<void, ngen::Error> FakeDevice::endFrame()
    {
        if (failEndFrame_.has_value())
        {
            // Like a lost submit: the frame is over and counts as submitted, but its commands are not kept.
            if (recording_)
            {
                commandList_->discard();
                endRecording();
            }
            return std::unexpected(std::exchange(failEndFrame_, std::nullopt).value());
        }
        if (!recording_)
        {
            report(Severity::Error, "endFrame: no frame is being recorded");
            return invalid("endFrame: no frame is being recorded");
        }
        frames_.push_back(commandList_->finish());
        endRecording();
        return {};
    }

    ngen::platform::PixelSize FakeDevice::swapChainWindowSize() const
    {
        // No swap chain while suspended or while either dimension is 0.
        if (!attached_ || suspended_ || size_.width == 0 || size_.height == 0)
        {
            return ngen::platform::PixelSize{0, 0};
        }
        return size_;
    }

    ngen::platform::PixelSize FakeDevice::swapChainSize() const
    {
        return rotateSize(swapChainWindowSize(), transform_);
    }

    SurfaceTransform FakeDevice::swapChainTransform() const
    {
        const ngen::platform::PixelSize windowSize = swapChainWindowSize();
        if (windowSize.width == 0 || windowSize.height == 0)
        {
            return SurfaceTransform::Identity;
        }
        return transform_;
    }

    DepthFormat FakeDevice::depthFormat() const
    {
        return DepthFormat::D32Float;
    }

    uint32_t FakeDevice::sampleCount() const
    {
        return sampleCount_;
    }

    std::expected<std::vector<std::byte>, ngen::Error> FakeDevice::pipelineCacheData() const
    {
        return pipelineCache_;
    }

    void FakeDevice::setSurfaceTransform(const SurfaceTransform transform)
    {
        surfaceTransform_ = transform;
    }

    void FakeDevice::waitIdle()
    {
        completeFrames();
    }

    uint32_t FakeDevice::bufferOffsetAlignment() const
    {
        return kBufferOffsetAlignment;
    }

    uint64_t FakeDevice::framesBegun() const
    {
        return framesBegun_;
    }

    uint64_t FakeDevice::framesFinished() const
    {
        return framesFinished_;
    }

    const std::vector<std::vector<RecordedCommand>> &FakeDevice::frames() const
    {
        return frames_;
    }

    size_t FakeDevice::liveBuffers() const
    {
        return buffers_.live() + buffers_.retired();
    }

    size_t FakeDevice::liveShaders() const
    {
        return shaders_.live() + shaders_.retired();
    }

    size_t FakeDevice::livePipelines() const
    {
        return pipelines_.live() + pipelines_.retired();
    }

    size_t FakeDevice::liveTextures() const
    {
        return textures_.live() + textures_.retired();
    }

    size_t FakeDevice::liveSamplers() const
    {
        return samplers_.live() + samplers_.retired();
    }

    size_t FakeDevice::liveBindGroups() const
    {
        return bindGroups_.live() + bindGroups_.retired();
    }

    void FakeDevice::completeFrames()
    {
        framesFinished_ = framesEnded_;
    }

    void FakeDevice::failNextBeginFrame(ngen::Error error)
    {
        failBeginFrame_ = std::move(error);
    }

    void FakeDevice::failNextEndFrame(ngen::Error error)
    {
        failEndFrame_ = std::move(error);
    }

    void FakeDevice::endRecording()
    {
        recording_ = false;
        ++framesEnded_;
        if (std::exchange(suspendAfterFrame_, false))
        {
            suspended_ = true;
        }
    }

    void FakeDevice::freeFinishedResources()
    {
        buffers_.freeFinished(framesFinished_);
        shaders_.freeFinished(framesFinished_);
        pipelines_.freeFinished(framesFinished_);
        textures_.freeFinished(framesFinished_);
        samplers_.freeFinished(framesFinished_);
        bindGroups_.freeFinished(framesFinished_);
    }
} // namespace ngen::rhi
