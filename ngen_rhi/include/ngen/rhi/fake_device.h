// Spec: rhi-fake. Behaviour changes go through it.
#pragma once

#include <ngen/rhi/command_list.h>
#include <ngen/rhi/descriptions.h>
#include <ngen/rhi/device.h>
#include <ngen/rhi/handle.h>
#include <ngen/rhi/retiring_pool.h>

#include <cstddef>
#include <cstdint>
#include <expected>
#include <memory>
#include <optional>
#include <span>
#include <string_view>
#include <variant>
#include <vector>

namespace ngen::rhi
{
    // One struct per CommandList call, holding its arguments. A barrier is recorded as the Barrier it was given;
    // the transitions beginRendering makes for itself are recorded as Barriers just before its
    // BeginRenderingCommand (the colour image's first, then the depth image's), and the transitions endFrame makes
    // are not recorded.
    struct BeginRenderingCommand
    {
        ColorTarget target;
        std::optional<DepthTarget> depth;

        friend bool operator==(const BeginRenderingCommand &, const BeginRenderingCommand &) = default;
    };

    struct EndRenderingCommand
    {
        friend bool operator==(const EndRenderingCommand &, const EndRenderingCommand &) = default;
    };

    struct SetViewportCommand
    {
        float x;
        float y;
        float width;
        float height;
        float minDepth;
        float maxDepth;

        friend bool operator==(const SetViewportCommand &, const SetViewportCommand &) = default;
    };

    struct SetScissorCommand
    {
        int32_t x;
        int32_t y;
        uint32_t width;
        uint32_t height;

        friend bool operator==(const SetScissorCommand &, const SetScissorCommand &) = default;
    };

    struct BindPipelineCommand
    {
        PipelineHandle pipeline;

        friend bool operator==(const BindPipelineCommand &, const BindPipelineCommand &) = default;
    };

    struct BindVertexBufferCommand
    {
        uint32_t binding;
        BufferHandle buffer;
        uint64_t offset;

        friend bool operator==(const BindVertexBufferCommand &, const BindVertexBufferCommand &) = default;
    };

    struct DrawCommand
    {
        uint32_t vertexCount;
        uint32_t instanceCount;
        uint32_t firstVertex;
        uint32_t firstInstance;

        friend bool operator==(const DrawCommand &, const DrawCommand &) = default;
    };

    struct BindIndexBufferCommand
    {
        BufferHandle buffer;
        IndexType type;
        uint64_t offset;

        friend bool operator==(const BindIndexBufferCommand &, const BindIndexBufferCommand &) = default;
    };

    struct DrawIndexedCommand
    {
        uint32_t indexCount;
        uint32_t instanceCount;
        uint32_t firstIndex;
        int32_t vertexOffset;
        uint32_t firstInstance;

        friend bool operator==(const DrawIndexedCommand &, const DrawIndexedCommand &) = default;
    };

    struct BindGroupCommand
    {
        BindingSlot slot;
        BindGroupHandle group;

        friend bool operator==(const BindGroupCommand &, const BindGroupCommand &) = default;
    };

    struct PushConstantsCommand
    {
        std::vector<std::byte> data;

        friend bool operator==(const PushConstantsCommand &, const PushConstantsCommand &) = default;
    };

    using RecordedCommand =
        std::variant<Barrier, BeginRenderingCommand, EndRenderingCommand, SetViewportCommand, SetScissorCommand,
                     BindPipelineCommand, BindVertexBufferCommand, DrawCommand, BindIndexBufferCommand,
                     DrawIndexedCommand, BindGroupCommand, PushConstantsCommand>;

    class FakeCommandList;
    class FakeResourceLiveness;

    // A Device that keeps resources in handle pools and records commands as values, for testing code built on
    // the RHI. It keeps every requirement of Device and CommandList, and draws to textures of every valid
    // sampleCount. Frames "execute" until completeFrames() is called, except that beginFrame completes the
    // oldest when no frame slot is free.
    class FakeDevice final : public Device
    {
    public:
        explicit FakeDevice(DeviceDescription description = {});
        ~FakeDevice() override;

        [[nodiscard]] std::expected<BufferHandle, ngen::Error> createBuffer(
            const BufferDescription &description) override;
        [[nodiscard]] std::expected<void, ngen::Error> writeBuffer(BufferHandle buffer, uint64_t offset,
                                                                   std::span<const std::byte> data) override;
        [[nodiscard]] std::expected<ShaderHandle, ngen::Error> createShader(
            const ShaderDescription &description) override;
        [[nodiscard]] std::expected<PipelineHandle, ngen::Error> createPipeline(
            const GraphicsPipelineDescription &description) override;
        [[nodiscard]] std::expected<TextureHandle, ngen::Error> createTexture(
            const TextureDescription &description) override;
        [[nodiscard]] std::expected<void, ngen::Error> writeTexture(TextureHandle texture,
                                                                    std::span<const std::byte> pixels) override;
        [[nodiscard]] std::optional<TextureDescription> textureDescription(TextureHandle texture) const override;
        [[nodiscard]] std::expected<SamplerHandle, ngen::Error> createSampler(
            const SamplerDescription &description) override;
        [[nodiscard]] std::expected<BindGroupHandle, ngen::Error> createBindGroup(
            const BindGroupDescription &description) override;

        void destroy(BufferHandle buffer) override;
        void destroy(ShaderHandle shader) override;
        void destroy(PipelineHandle pipeline) override;
        void destroy(TextureHandle texture) override;
        void destroy(SamplerHandle sampler) override;
        void destroy(BindGroupHandle group) override;

        [[nodiscard]] std::expected<void, ngen::Error> attachWindow(const ngen::platform::NativeWindow &window,
                                                                    ngen::platform::PixelSize size) override;
        void onResized(ngen::platform::PixelSize size) override;
        void onSuspended() override;
        [[nodiscard]] std::expected<void, ngen::Error> onResumed(const ngen::platform::NativeWindow &window,
                                                                 ngen::platform::PixelSize size) override;

        [[nodiscard]] std::expected<CommandList *, ngen::Error> beginFrame() override;
        [[nodiscard]] std::expected<void, ngen::Error> endFrame() override;
        [[nodiscard]] ngen::platform::PixelSize swapChainSize() const override;
        [[nodiscard]] SurfaceTransform swapChainTransform() const override;
        [[nodiscard]] ngen::platform::PixelSize swapChainWindowSize() const override;
        // D32Float.
        [[nodiscard]] DepthFormat depthFormat() const override;
        // The description's sampleCount, as given.
        [[nodiscard]] uint32_t sampleCount() const override;
        // The description's pipelineCache, as given. The fake compiles nothing, so it sends no message about it.
        [[nodiscard]] std::expected<std::vector<std::byte>, ngen::Error> pipelineCacheData() const override;
        void waitIdle() override;
        // 256, the most any device asks for, so code that passes on the fake is aligned for every device.
        [[nodiscard]] uint32_t bufferOffsetAlignment() const override;
        [[nodiscard]] uint64_t framesBegun() const override;
        [[nodiscard]] uint64_t framesFinished() const override;

        // The transform the fake surface reports, Identity until called. Takes effect at the next beginFrame,
        // as a resize does.
        void setSurfaceTransform(SurfaceTransform transform);

        // The commands of each frame ended so far, in order.
        [[nodiscard]] const std::vector<std::vector<RecordedCommand>> &frames() const;

        // Resources not yet freed: live ones, and destroyed ones a frame in flight may still use.
        [[nodiscard]] size_t liveBuffers() const;
        [[nodiscard]] size_t liveShaders() const;
        [[nodiscard]] size_t livePipelines() const;
        [[nodiscard]] size_t liveTextures() const;
        [[nodiscard]] size_t liveSamplers() const;
        [[nodiscard]] size_t liveBindGroups() const;

        // Marks every submitted frame as finished on the "GPU".
        void completeFrames();

        // The next beginFrame / endFrame returns this error instead of doing its work, without a message to
        // the sink. Applies to one call; setting it again before then replaces it. A failed endFrame still ends
        // the open frame, but the frame is not added to frames().
        void failNextBeginFrame(ngen::Error error);
        void failNextEndFrame(ngen::Error error);

    private:
        friend class FakeCommandList;
        friend class FakeResourceLiveness;

        // Only the size and usage are kept: writes are range-checked and not stored.
        struct FakeBuffer
        {
            uint64_t size;
            BufferUsage usage;
        };

        struct FakeShader
        {
            std::vector<std::byte> bytecode;
        };

        // What a bind group entry's resource names, for validate. One overload per alternative of BoundResource.
        [[nodiscard]] BoundDescription findBound(BufferHandle buffer) const;
        [[nodiscard]] BoundDescription findBound(const BufferRange &range) const;
        [[nodiscard]] BoundDescription findBound(const TexelBuffer &texels) const;
        [[nodiscard]] BoundDescription findBound(TextureHandle texture) const;
        [[nodiscard]] BoundDescription findBound(SamplerHandle sampler) const;

        void report(Severity severity, std::string_view message) const;
        void freeFinishedResources();
        // The open frame is over, failed or not; a suspend waiting for it takes effect.
        void endRecording();

        MessageSink sink_;
        uint32_t sampleCount_;
        std::vector<std::byte> pipelineCache_;
        RetiringPool<BufferTag, FakeBuffer> buffers_;
        RetiringPool<ShaderTag, FakeShader> shaders_;
        RetiringPool<PipelineTag, GraphicsPipelineDescription> pipelines_;
        // A texture keeps its description but not its pixels; a sampler keeps its description.
        RetiringPool<TextureTag, TextureDescription> textures_;
        RetiringPool<SamplerTag, SamplerDescription> samplers_;
        // A bind group keeps its description, and so the handles it was made from.
        RetiringPool<BindGroupTag, BindGroupDescription> bindGroups_;

        bool attached_ = false;
        bool suspended_ = false;
        // onSuspended came while recording_.
        bool suspendAfterFrame_ = false;
        ngen::platform::PixelSize size_{0, 0};
        std::optional<ngen::platform::PixelSize> pendingSize_;
        // size_ is in window orientation; the transform swaps it for swapChainSize().
        SurfaceTransform transform_ = SurfaceTransform::Identity;
        SurfaceTransform surfaceTransform_ = SurfaceTransform::Identity;

        std::unique_ptr<FakeCommandList> commandList_;
        bool recording_ = false;
        uint64_t framesBegun_ = 0;
        uint64_t framesFinished_ = 0;
        // Frames ended, failed ones included: completeFrames finishes all of them, though frames_ lacks the failed.
        uint64_t framesEnded_ = 0;
        std::optional<ngen::Error> failBeginFrame_;
        std::optional<ngen::Error> failEndFrame_;
        std::vector<std::vector<RecordedCommand>> frames_;
    };
} // namespace ngen::rhi
