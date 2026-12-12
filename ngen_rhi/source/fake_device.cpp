// Spec: rhi. Behaviour changes go through it.
#include <ngen/rhi/fake_device.h>

#include <ngen/rhi/binding_state.h>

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

    // Records its calls as RecordedCommand values, after checking call order and handles.
    class FakeCommandList final : public CommandList
    {
    public:
        explicit FakeCommandList(FakeDevice &device) : device_(device)
        {
        }

        void begin()
        {
            commands_.clear();
            rendering_ = false;
            recording_ = true;
            swapChainImageState_ = ResourceState::Undefined;
            depthImageState_ = ResourceState::Undefined;
            bindingState_.beginFrame();
        }

        // Hands over the recorded commands; reports a rendering pass left open. The image's move to Present is
        // not recorded.
        std::vector<RecordedCommand> finish()
        {
            if (rendering_)
            {
                device_.report(Severity::Error, "endFrame: beginRendering has no matching endRendering");
                rendering_ = false;
            }
            recording_ = false;
            return std::move(commands_);
        }

        // Ends the frame without handing over its commands or reporting anything, for an endFrame that fails.
        void discard()
        {
            commands_.clear();
            rendering_ = false;
            recording_ = false;
        }

        void barrier(const Barrier &barrier) override
        {
            if (!requireRecording("barrier"))
            {
                return;
            }
            if (rendering_)
            {
                device_.report(Severity::Error, "barrier: called inside beginRendering and endRendering");
                return;
            }
            ResourceState *const state = trackedState(barrier.target);
            if (state == nullptr)
            {
                device_.report(Severity::Error, "barrier: a TestImage is a test-only target with no image behind it");
                return;
            }
            if (const auto valid = validate(barrier, *state); !valid)
            {
                device_.report(Severity::Error, valid.error().message);
                return;
            }
            *state = barrier.after;
            commands_.push_back(barrier);
        }

        void beginRendering(const ColorTarget &target, const DepthTarget *const depth) override
        {
            if (!requireRecording("beginRendering"))
            {
                return;
            }
            if (rendering_)
            {
                device_.report(Severity::Error, "beginRendering: already rendering");
                return;
            }
            if (depth != nullptr)
            {
                if (const auto valid = validate(*depth); !valid)
                {
                    device_.report(Severity::Error, "beginRendering: " + valid.error().message);
                    return;
                }
            }
            // The images' own moves to their attachment states are recorded as the barriers they stand for.
            if (swapChainImageState_ != ResourceState::ColorAttachment)
            {
                commands_.push_back(
                    Barrier{SwapChainImage{}, swapChainImageState_, ResourceState::ColorAttachment});
                swapChainImageState_ = ResourceState::ColorAttachment;
            }
            if (depth != nullptr && depthImageState_ != ResourceState::DepthAttachment)
            {
                commands_.push_back(Barrier{SwapChainDepth{}, depthImageState_, ResourceState::DepthAttachment});
                depthImageState_ = ResourceState::DepthAttachment;
            }
            rendering_ = true;
            bindingState_.beginPass(depth != nullptr);
            commands_.push_back(BeginRenderingCommand{
                target, depth != nullptr ? std::optional<DepthTarget>(*depth) : std::nullopt});
        }

        void endRendering() override
        {
            if (!requireRecording("endRendering"))
            {
                return;
            }
            if (!rendering_)
            {
                device_.report(Severity::Error, "endRendering: not rendering");
                return;
            }
            rendering_ = false;
            commands_.push_back(EndRenderingCommand{});
        }

        void setViewport(const float x, const float y, const float width, const float height, const float minDepth,
                         const float maxDepth) override
        {
            if (!requireRecording("setViewport"))
            {
                return;
            }
            commands_.push_back(SetViewportCommand{x, y, width, height, minDepth, maxDepth});
        }

        void setScissor(const int32_t x, const int32_t y, const uint32_t width, const uint32_t height) override
        {
            if (!requireRecording("setScissor"))
            {
                return;
            }
            commands_.push_back(SetScissorCommand{x, y, width, height});
        }

        void bindPipeline(const PipelineHandle pipeline) override
        {
            if (!requireRecording("bindPipeline") || !requireRendering("bindPipeline"))
            {
                return;
            }
            const GraphicsPipelineDescription *const target = device_.pipelines_.get(pipeline);
            if (target == nullptr)
            {
                device_.report(Severity::Error, "bindPipeline: the pipeline handle is null or stale");
                return;
            }
            if (const auto bound = bindingState_.bindPipeline(*target); !bound)
            {
                device_.report(Severity::Error, bound.error().message);
                return;
            }
            commands_.push_back(BindPipelineCommand{pipeline});
        }

        void bindVertexBuffer(const uint32_t binding, const BufferHandle buffer, const uint64_t offset) override
        {
            if (!requireRecording("bindVertexBuffer") || !requireRendering("bindVertexBuffer"))
            {
                return;
            }
            const FakeDevice::FakeBuffer *const target = device_.buffers_.get(buffer);
            if (target == nullptr)
            {
                device_.report(Severity::Error, "bindVertexBuffer: the buffer handle is null or stale");
                return;
            }
            if ((target->usage & BufferUsage::Vertex) == static_cast<BufferUsage>(0))
            {
                device_.report(Severity::Error,
                               "bindVertexBuffer: the buffer was not created with BufferUsage::Vertex");
                return;
            }
            if (offset >= target->size)
            {
                device_.report(Severity::Error, "bindVertexBuffer: the offset is not inside the buffer");
                return;
            }
            commands_.push_back(BindVertexBufferCommand{binding, buffer, offset});
        }

        void bindIndexBuffer(const BufferHandle buffer, const IndexType type, const uint64_t offset) override
        {
            if (!requireRecording("bindIndexBuffer") || !requireRendering("bindIndexBuffer"))
            {
                return;
            }
            const FakeDevice::FakeBuffer *const target = device_.buffers_.get(buffer);
            if (target == nullptr)
            {
                device_.report(Severity::Error, "bindIndexBuffer: the buffer handle is null or stale");
                return;
            }
            if (const auto bound = bindingState_.bindIndexBuffer(target->usage, target->size, type, offset); !bound)
            {
                device_.report(Severity::Error, bound.error().message);
                return;
            }
            commands_.push_back(BindIndexBufferCommand{buffer, type, offset});
        }

        void bindGroup(const BindingSlot slot, const BindGroupHandle group) override
        {
            if (!requireRecording("bindGroup") || !requireRendering("bindGroup"))
            {
                return;
            }
            if (const auto bound = bindingState_.bindGroup(slot, device_.bindGroups_.get(group), FakeResourceLiveness(device_));
                !bound)
            {
                device_.report(Severity::Error, bound.error().message);
                return;
            }
            commands_.push_back(BindGroupCommand{slot, group});
        }

        void pushConstants(const std::span<const std::byte> data) override
        {
            if (!requireRecording("pushConstants") || !requireRendering("pushConstants"))
            {
                return;
            }
            if (const auto set = bindingState_.pushConstants(data.size()); !set)
            {
                device_.report(Severity::Error, set.error().message);
                return;
            }
            commands_.push_back(PushConstantsCommand{std::vector<std::byte>(data.begin(), data.end())});
        }

        void draw(const uint32_t vertexCount, const uint32_t instanceCount, const uint32_t firstVertex,
                  const uint32_t firstInstance) override
        {
            if (!requireRecording("draw") || !requireRendering("draw"))
            {
                return;
            }
            if (const auto ready = bindingState_.draw(); !ready)
            {
                device_.report(Severity::Error, ready.error().message);
                return;
            }
            commands_.push_back(DrawCommand{vertexCount, instanceCount, firstVertex, firstInstance});
        }

        void drawIndexed(const uint32_t indexCount, const uint32_t instanceCount, const uint32_t firstIndex,
                         const int32_t vertexOffset, const uint32_t firstInstance) override
        {
            if (!requireRecording("drawIndexed") || !requireRendering("drawIndexed"))
            {
                return;
            }
            if (const auto ready = bindingState_.drawIndexed(); !ready)
            {
                device_.report(Severity::Error, ready.error().message);
                return;
            }
            commands_.push_back(DrawIndexedCommand{indexCount, instanceCount, firstIndex, vertexOffset, firstInstance});
        }

    private:
        // The state tracked for a target, or null for one with no image behind it. One overload per BarrierTarget
        // alternative (alternativeState, named apart from this entry point so an unhandled target has no
        // viable overload), so a target added later fails to compile here.
        ResourceState *trackedState(const BarrierTarget &target)
        {
            return std::visit([this](const auto &alternative) { return alternativeState(alternative); }, target);
        }

        ResourceState *alternativeState(const SwapChainImage &)
        {
            return &swapChainImageState_;
        }

        ResourceState *alternativeState(const SwapChainDepth &)
        {
            return &depthImageState_;
        }

        ResourceState *alternativeState(const TestImage &)
        {
            return nullptr;
        }

        bool requireRecording(const char *const command)
        {
            if (recording_)
            {
                return true;
            }
            device_.report(Severity::Error, std::string(command) + " called after endFrame");
            return false;
        }

        bool requireRendering(const char *const command)
        {
            if (rendering_)
            {
                return true;
            }
            device_.report(Severity::Error, std::string(command) + ": called outside beginRendering and endRendering");
            return false;
        }

        FakeDevice &device_;
        std::vector<RecordedCommand> commands_;
        bool rendering_ = false;
        bool recording_ = false;
        ResourceState swapChainImageState_ = ResourceState::Undefined;
        ResourceState depthImageState_ = ResourceState::Undefined;
        BindingState bindingState_;
    };

    namespace
    {
        std::unexpected<ngen::Error> invalid(std::string message)
        {
            return std::unexpected(ngen::makeError(ngen::ErrorCode::InvalidArgument, std::move(message)));
        }

        template <typename Tag, typename T>
        void retire(HandlePool<Tag, T> &pool, const Handle<Tag> handle, const uint64_t framesBegun,
                    std::vector<uint64_t> &retired)
        {
            if (pool.remove(handle).has_value())
            {
                retired.push_back(framesBegun);
            }
        }
    } // namespace

    FakeDevice::FakeDevice(DeviceDescription description)
        : sink_(std::move(description.messageSink)), commandList_(std::make_unique<FakeCommandList>(*this))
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
        // 4 bytes per pixel in both formats; computed in 64 bits, as 4096 x 4096 x 4 fits.
        const uint64_t expected = uint64_t{target->width} * target->height * 4;
        if (pixels.size() != expected)
        {
            return invalid("writeTexture: pixels is " + std::to_string(pixels.size()) + " bytes, but width x height x 4 is " +
                           std::to_string(expected));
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
            const std::string binding = "BindGroupDescription.entries: binding " + std::to_string(entry.binding);
            if (!isLive(FakeResourceLiveness(*this), entry))
            {
                return invalid(binding + " names a null or stale handle");
            }
            if (const BufferHandle *buffer = std::get_if<BufferHandle>(&entry.resource);
                buffer != nullptr && (buffers_.get(*buffer)->usage & BufferUsage::Uniform) == static_cast<BufferUsage>(0))
            {
                return invalid(binding + " is a buffer not created with BufferUsage::Uniform");
            }
        }
        return bindGroups_.insert(description);
    }

    void FakeDevice::destroy(const BufferHandle buffer)
    {
        retire(buffers_, buffer, framesBegun_, retiredBuffers_);
    }

    void FakeDevice::destroy(const ShaderHandle shader)
    {
        retire(shaders_, shader, framesBegun_, retiredShaders_);
    }

    void FakeDevice::destroy(const PipelineHandle pipeline)
    {
        retire(pipelines_, pipeline, framesBegun_, retiredPipelines_);
    }

    void FakeDevice::destroy(const TextureHandle texture)
    {
        retire(textures_, texture, framesBegun_, retiredTextures_);
    }

    void FakeDevice::destroy(const SamplerHandle sampler)
    {
        retire(samplers_, sampler, framesBegun_, retiredSamplers_);
    }

    void FakeDevice::destroy(const BindGroupHandle group)
    {
        retire(bindGroups_, group, framesBegun_, retiredBindGroups_);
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
        if (attached_)
        {
            suspended_ = true;
        }
    }

    std::expected<void, ngen::Error> FakeDevice::onResumed(const ngen::platform::NativeWindow &,
                                                           const ngen::platform::PixelSize size)
    {
        if (!attached_)
        {
            return invalid("onResumed: no window is attached");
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
                recording_ = false;
                ++framesEnded_;
            }
            return std::unexpected(std::exchange(failEndFrame_, std::nullopt).value());
        }
        if (!recording_)
        {
            report(Severity::Error, "endFrame: no frame is being recorded");
            return invalid("endFrame: no frame is being recorded");
        }
        frames_.push_back(commandList_->finish());
        recording_ = false;
        ++framesEnded_;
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
        const ngen::platform::PixelSize windowSize = swapChainWindowSize();
        if (transform_ == SurfaceTransform::Rotate90 || transform_ == SurfaceTransform::Rotate270)
        {
            return ngen::platform::PixelSize{windowSize.height, windowSize.width};
        }
        return windowSize;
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

    void FakeDevice::setSurfaceTransform(const SurfaceTransform transform)
    {
        surfaceTransform_ = transform;
    }

    void FakeDevice::waitIdle()
    {
        completeFrames();
    }

    const std::vector<std::vector<RecordedCommand>> &FakeDevice::frames() const
    {
        return frames_;
    }

    size_t FakeDevice::liveBuffers() const
    {
        return buffers_.size() + retiredBuffers_.size();
    }

    size_t FakeDevice::liveShaders() const
    {
        return shaders_.size() + retiredShaders_.size();
    }

    size_t FakeDevice::livePipelines() const
    {
        return pipelines_.size() + retiredPipelines_.size();
    }

    size_t FakeDevice::liveTextures() const
    {
        return textures_.size() + retiredTextures_.size();
    }

    size_t FakeDevice::liveSamplers() const
    {
        return samplers_.size() + retiredSamplers_.size();
    }

    size_t FakeDevice::liveBindGroups() const
    {
        return bindGroups_.size() + retiredBindGroups_.size();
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

    void FakeDevice::freeFinishedResources()
    {
        const auto isFinished = [this](const uint64_t retiredAt) { return retiredAt <= framesFinished_; };
        std::erase_if(retiredBuffers_, isFinished);
        std::erase_if(retiredShaders_, isFinished);
        std::erase_if(retiredPipelines_, isFinished);
        std::erase_if(retiredTextures_, isFinished);
        std::erase_if(retiredSamplers_, isFinished);
        std::erase_if(retiredBindGroups_, isFinished);
    }
} // namespace ngen::rhi
