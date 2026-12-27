// Spec: renderer. Behaviour changes go through it.
#pragma once

#include <ngen/error.h>
#include <ngen/rhi/fake_device.h>

#include <cstddef>
#include <cstdint>
#include <expected>
#include <optional>
#include <span>
#include <vector>

namespace ngen::renderer::tests
{
    // The kind of resource a destroy call named.
    enum class Destroyed
    {
        Buffer,
        Shader,
        Pipeline,
        Texture,
        Sampler,
        BindGroup,
    };

    // Forwards to a FakeDevice, recording what the renderer asks of it and failing the calls a test switches on.
    // A failing call returns DeviceLost and does not reach the FakeDevice. Buffers, bind groups and pipelines are
    // counted and recorded only once the FakeDevice has created them, so a call it refuses counts for nothing.
    class ForwardingDevice final : public rhi::Device
    {
    public:
        explicit ForwardingDevice(rhi::FakeDevice &inner) : inner_(inner) {}

        bool failCreateShader = false;
        bool failCreatePipeline = false;
        bool failCreateBuffer = false;
        bool failEndFrame = false;
        bool failWriteBuffer = false;
        // createBuffer / createBindGroup / createPipeline / writeBuffer fail once this many have succeeded, so a test
        // can reach the second one.
        size_t buffersAllowed = SIZE_MAX;
        size_t bindGroupsAllowed = SIZE_MAX;
        size_t pipelinesAllowed = SIZE_MAX;
        size_t writesAllowed = SIZE_MAX;

        std::optional<rhi::GraphicsPipelineDescription> lastPipeline;
        std::vector<rhi::GraphicsPipelineDescription> pipelineDescriptions;
        std::vector<rhi::PipelineHandle> createdPipelines;
        std::vector<rhi::BufferDescription> bufferDescriptions;
        std::vector<std::vector<std::byte>> bufferWrites;
        std::vector<uint64_t> bufferWriteOffsets; // the offset of each of bufferWrites
        size_t bindGroupsCreated = 0;
        std::vector<rhi::BindGroupDescription> bindGroupDescriptions;
        std::vector<rhi::BindGroupHandle> createdBindGroups;
        std::vector<rhi::TextureDescription> textureDescriptions;
        std::vector<std::vector<std::byte>> textureWrites;
        std::vector<rhi::TextureHandle> createdTextures;
        std::vector<rhi::SamplerDescription> samplerDescriptions;
        std::vector<Destroyed> destroyed; // each destroy call, in order
        // How many of the destroy calls came before the last endFrame call; none until there is one.
        std::optional<size_t> destroyedBeforeEndFrame;

        // Forgets the buffers, textures, samplers, writes and bind groups seen so far (not the pipelines), so a test
        // that made its materials first counts only what a frame does.
        void forgetResourceCalls()
        {
            bufferDescriptions.clear();
            bufferWrites.clear();
            bufferWriteOffsets.clear();
            bindGroupsCreated = 0;
            bindGroupDescriptions.clear();
            createdBindGroups.clear();
            textureDescriptions.clear();
            textureWrites.clear();
            createdTextures.clear();
            samplerDescriptions.clear();
        }

        static ngen::Error lost(const char *const what)
        {
            return ngen::makeError(ngen::ErrorCode::DeviceLost, what);
        }

        std::expected<rhi::BufferHandle, ngen::Error> createBuffer(const rhi::BufferDescription &d) override
        {
            if (failCreateBuffer || bufferDescriptions.size() >= buffersAllowed)
            {
                return std::unexpected(lost("createBuffer failed for the test"));
            }
            auto created = inner_.createBuffer(d);
            if (created)
            {
                bufferDescriptions.push_back(d);
            }
            return created;
        }
        std::expected<void, ngen::Error> writeBuffer(const rhi::BufferHandle b, const uint64_t offset,
                                                     const std::span<const std::byte> data) override
        {
            if (failWriteBuffer || bufferWrites.size() >= writesAllowed)
            {
                return std::unexpected(lost("writeBuffer failed for the test"));
            }
            bufferWrites.emplace_back(data.begin(), data.end());
            bufferWriteOffsets.push_back(offset);
            return inner_.writeBuffer(b, offset, data);
        }
        std::expected<rhi::ShaderHandle, ngen::Error> createShader(const rhi::ShaderDescription &d) override
        {
            if (failCreateShader)
            {
                return std::unexpected(lost("createShader failed for the test"));
            }
            return inner_.createShader(d);
        }
        std::expected<rhi::PipelineHandle, ngen::Error> createPipeline(
            const rhi::GraphicsPipelineDescription &d) override
        {
            if (failCreatePipeline || createdPipelines.size() >= pipelinesAllowed)
            {
                return std::unexpected(lost("createPipeline failed for the test"));
            }
            lastPipeline = d;
            auto created = inner_.createPipeline(d);
            if (created)
            {
                pipelineDescriptions.push_back(d);
                createdPipelines.push_back(*created);
            }
            return created;
        }
        std::expected<rhi::TextureHandle, ngen::Error> createTexture(const rhi::TextureDescription &d) override
        {
            auto created = inner_.createTexture(d);
            if (created)
            {
                textureDescriptions.push_back(d);
                createdTextures.push_back(*created);
            }
            return created;
        }
        std::expected<void, ngen::Error> writeTexture(const rhi::TextureHandle t,
                                                      const std::span<const std::byte> pixels) override
        {
            textureWrites.emplace_back(pixels.begin(), pixels.end());
            return inner_.writeTexture(t, pixels);
        }
        std::optional<rhi::TextureDescription> textureDescription(const rhi::TextureHandle t) const override
        {
            return inner_.textureDescription(t);
        }
        std::expected<rhi::SamplerHandle, ngen::Error> createSampler(const rhi::SamplerDescription &d) override
        {
            samplerDescriptions.push_back(d);
            return inner_.createSampler(d);
        }
        std::expected<rhi::BindGroupHandle, ngen::Error> createBindGroup(const rhi::BindGroupDescription &d) override
        {
            if (bindGroupsCreated >= bindGroupsAllowed)
            {
                return std::unexpected(lost("createBindGroup failed for the test"));
            }
            auto created = inner_.createBindGroup(d);
            if (created)
            {
                ++bindGroupsCreated;
                bindGroupDescriptions.push_back(d);
                createdBindGroups.push_back(*created);
            }
            return created;
        }
        void destroy(const rhi::BufferHandle h) override
        {
            destroyed.push_back(Destroyed::Buffer);
            inner_.destroy(h);
        }
        void destroy(const rhi::ShaderHandle h) override
        {
            destroyed.push_back(Destroyed::Shader);
            inner_.destroy(h);
        }
        void destroy(const rhi::PipelineHandle h) override
        {
            destroyed.push_back(Destroyed::Pipeline);
            inner_.destroy(h);
        }
        void destroy(const rhi::TextureHandle h) override
        {
            destroyed.push_back(Destroyed::Texture);
            inner_.destroy(h);
        }
        void destroy(const rhi::SamplerHandle h) override
        {
            destroyed.push_back(Destroyed::Sampler);
            inner_.destroy(h);
        }
        void destroy(const rhi::BindGroupHandle h) override
        {
            destroyed.push_back(Destroyed::BindGroup);
            inner_.destroy(h);
        }
        std::expected<void, ngen::Error> attachWindow(const platform::NativeWindow &window,
                                                      const platform::PixelSize size) override
        {
            return inner_.attachWindow(window, size);
        }
        void onResized(const platform::PixelSize size) override { inner_.onResized(size); }
        void onSuspended() override { inner_.onSuspended(); }
        std::expected<void, ngen::Error> onResumed(const platform::NativeWindow &window,
                                                   const platform::PixelSize size) override
        {
            return inner_.onResumed(window, size);
        }
        std::expected<rhi::CommandList *, ngen::Error> beginFrame() override { return inner_.beginFrame(); }
        std::expected<void, ngen::Error> endFrame() override
        {
            destroyedBeforeEndFrame = destroyed.size();
            if (failEndFrame)
            {
                return std::unexpected(lost("endFrame failed for the test"));
            }
            return inner_.endFrame();
        }
        platform::PixelSize swapChainSize() const override { return inner_.swapChainSize(); }
        rhi::SurfaceTransform swapChainTransform() const override { return inner_.swapChainTransform(); }
        platform::PixelSize swapChainWindowSize() const override { return inner_.swapChainWindowSize(); }
        rhi::DepthFormat depthFormat() const override { return inner_.depthFormat(); }
        uint32_t sampleCount() const override { return inner_.sampleCount(); }
        std::expected<std::vector<std::byte>, ngen::Error> pipelineCacheData() const override
        {
            return inner_.pipelineCacheData();
        }
        void waitIdle() override { inner_.waitIdle(); }
        uint32_t bufferOffsetAlignment() const override { return inner_.bufferOffsetAlignment(); }
        uint64_t framesBegun() const override { return inner_.framesBegun(); }
        uint64_t framesFinished() const override { return inner_.framesFinished(); }

    private:
        rhi::FakeDevice &inner_;
    };
} // namespace ngen::renderer::tests
