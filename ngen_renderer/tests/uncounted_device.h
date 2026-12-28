// Spec: renderer. Behaviour changes go through it.
#pragma once

#include "allocation_counter.h"

#include <ngen/error.h>
#include <ngen/platform/window.h>
#include <ngen/renderer/render_list.h>
#include <ngen/renderer/renderer.h>
#include <ngen/rhi/command_list.h>
#include <ngen/rhi/descriptions.h>
#include <ngen/rhi/device.h>
#include <ngen/rhi/handle.h>

#include <gtest/gtest.h>

#include <cstddef>
#include <cstdint>
#include <expected>
#include <optional>
#include <span>
#include <vector>

namespace ngen::renderer::tests
{
    // Counts the calling thread's allocations, and can leave out those of a part of the work.
    class PausableCount
    {
    public:
        // The number of allocations `work` makes, less those made during a Pause.
        template <typename Work>
        [[nodiscard]] size_t during(Work &&work)
        {
            total_ = 0;
            counting_.emplace();
            work();
            stop();
            return total_;
        }

        // Leaves out what the thread allocates for as long as it lives. It does nothing while nothing is counted.
        class Pause
        {
        public:
            explicit Pause(PausableCount &count) : count_(count.counting_ ? &count : nullptr)
            {
                if (count_ != nullptr)
                {
                    count_->stop();
                }
            }
            ~Pause()
            {
                if (count_ != nullptr)
                {
                    count_->counting_.emplace();
                }
            }
            Pause(const Pause &) = delete;
            Pause &operator=(const Pause &) = delete;

        private:
            PausableCount *count_;
        };

    private:
        void stop()
        {
            total_ += counting_->count();
            counting_.reset();
        }

        std::optional<AllocationCounting> counting_;
        size_t total_ = 0;
    };

    // Forwards to the command list of the device behind an UncountedDevice.
    class UncountedCommandList final : public rhi::CommandList
    {
    public:
        explicit UncountedCommandList(PausableCount &count) : count_(count) {}

        void forwardTo(rhi::CommandList *const inner) { inner_ = inner; }

        void barrier(const rhi::Barrier &barrier) override
        {
            const PausableCount::Pause pause(count_);
            inner_->barrier(barrier);
        }
        void beginRendering(const rhi::ColorTarget &target, const rhi::DepthTarget *const depth) override
        {
            const PausableCount::Pause pause(count_);
            inner_->beginRendering(target, depth);
        }
        void endRendering() override
        {
            const PausableCount::Pause pause(count_);
            inner_->endRendering();
        }
        void setViewport(const float x, const float y, const float width, const float height, const float minDepth,
                         const float maxDepth) override
        {
            const PausableCount::Pause pause(count_);
            inner_->setViewport(x, y, width, height, minDepth, maxDepth);
        }
        void setScissor(const int32_t x, const int32_t y, const uint32_t width, const uint32_t height) override
        {
            const PausableCount::Pause pause(count_);
            inner_->setScissor(x, y, width, height);
        }
        void bindPipeline(const rhi::PipelineHandle pipeline) override
        {
            const PausableCount::Pause pause(count_);
            inner_->bindPipeline(pipeline);
        }
        void bindVertexBuffer(const uint32_t binding, const rhi::BufferHandle buffer, const uint64_t offset) override
        {
            const PausableCount::Pause pause(count_);
            inner_->bindVertexBuffer(binding, buffer, offset);
        }
        void bindIndexBuffer(const rhi::BufferHandle buffer, const rhi::IndexType type, const uint64_t offset) override
        {
            const PausableCount::Pause pause(count_);
            inner_->bindIndexBuffer(buffer, type, offset);
        }
        void bindGroup(const rhi::BindingSlot slot, const rhi::BindGroupHandle group) override
        {
            const PausableCount::Pause pause(count_);
            inner_->bindGroup(slot, group);
        }
        void pushConstants(const std::span<const std::byte> data) override
        {
            const PausableCount::Pause pause(count_);
            inner_->pushConstants(data);
        }
        void draw(const uint32_t vertexCount, const uint32_t instanceCount, const uint32_t firstVertex,
                  const uint32_t firstInstance) override
        {
            const PausableCount::Pause pause(count_);
            inner_->draw(vertexCount, instanceCount, firstVertex, firstInstance);
        }
        void drawIndexed(const uint32_t indexCount, const uint32_t instanceCount, const uint32_t firstIndex,
                         const int32_t vertexOffset, const uint32_t firstInstance) override
        {
            const PausableCount::Pause pause(count_);
            inner_->drawIndexed(indexCount, instanceCount, firstIndex, vertexOffset, firstInstance);
        }

    private:
        PausableCount &count_;
        rhi::CommandList *inner_ = nullptr;
    };

    // Forwards to another device, whose allocations inside a call, its command list's included, `count` leaves out.
    class UncountedDevice final : public rhi::Device
    {
    public:
        explicit UncountedDevice(rhi::Device &inner) : inner_(inner) {}

        PausableCount count;

        std::expected<rhi::BufferHandle, ngen::Error> createBuffer(const rhi::BufferDescription &d) override
        {
            const PausableCount::Pause pause(count);
            return inner_.createBuffer(d);
        }
        std::expected<void, ngen::Error> writeBuffer(const rhi::BufferHandle b, const uint64_t offset,
                                                     const std::span<const std::byte> data) override
        {
            const PausableCount::Pause pause(count);
            return inner_.writeBuffer(b, offset, data);
        }
        std::expected<rhi::ShaderHandle, ngen::Error> createShader(const rhi::ShaderDescription &d) override
        {
            const PausableCount::Pause pause(count);
            return inner_.createShader(d);
        }
        std::expected<rhi::PipelineHandle, ngen::Error> createPipeline(
            const rhi::GraphicsPipelineDescription &d) override
        {
            const PausableCount::Pause pause(count);
            return inner_.createPipeline(d);
        }
        std::expected<rhi::TextureHandle, ngen::Error> createTexture(const rhi::TextureDescription &d) override
        {
            const PausableCount::Pause pause(count);
            return inner_.createTexture(d);
        }
        std::expected<void, ngen::Error> writeTexture(const rhi::TextureHandle t,
                                                      const std::span<const std::byte> pixels) override
        {
            const PausableCount::Pause pause(count);
            return inner_.writeTexture(t, pixels);
        }
        std::optional<rhi::TextureDescription> textureDescription(const rhi::TextureHandle t) const override
        {
            return inner_.textureDescription(t);
        }
        std::expected<rhi::SamplerHandle, ngen::Error> createSampler(const rhi::SamplerDescription &d) override
        {
            const PausableCount::Pause pause(count);
            return inner_.createSampler(d);
        }
        std::expected<rhi::BindGroupHandle, ngen::Error> createBindGroup(const rhi::BindGroupDescription &d) override
        {
            const PausableCount::Pause pause(count);
            return inner_.createBindGroup(d);
        }
        void destroy(const rhi::BufferHandle h) override { destroyUncounted(h); }
        void destroy(const rhi::ShaderHandle h) override { destroyUncounted(h); }
        void destroy(const rhi::PipelineHandle h) override { destroyUncounted(h); }
        void destroy(const rhi::TextureHandle h) override { destroyUncounted(h); }
        void destroy(const rhi::SamplerHandle h) override { destroyUncounted(h); }
        void destroy(const rhi::BindGroupHandle h) override { destroyUncounted(h); }
        std::expected<void, ngen::Error> attachWindow(const platform::NativeWindow &window,
                                                      const platform::PixelSize size) override
        {
            const PausableCount::Pause pause(count);
            return inner_.attachWindow(window, size);
        }
        void onResized(const platform::PixelSize size) override
        {
            const PausableCount::Pause pause(count);
            inner_.onResized(size);
        }
        void onSuspended() override
        {
            const PausableCount::Pause pause(count);
            inner_.onSuspended();
        }
        std::expected<void, ngen::Error> onResumed(const platform::NativeWindow &window,
                                                   const platform::PixelSize size) override
        {
            const PausableCount::Pause pause(count);
            return inner_.onResumed(window, size);
        }
        std::expected<rhi::CommandList *, ngen::Error> beginFrame() override
        {
            const PausableCount::Pause pause(count);
            auto begun = inner_.beginFrame();
            if (begun && *begun != nullptr)
            {
                commands_.forwardTo(*begun);
                return &commands_;
            }
            return begun;
        }
        std::expected<void, ngen::Error> endFrame() override
        {
            const PausableCount::Pause pause(count);
            return inner_.endFrame();
        }
        std::expected<std::vector<std::byte>, ngen::Error> pipelineCacheData() const override
        {
            return inner_.pipelineCacheData();
        }
        void waitIdle() override
        {
            const PausableCount::Pause pause(count);
            inner_.waitIdle();
        }
        // These give plain values, and so does textureDescription: what one allocates is counted.
        platform::PixelSize swapChainSize() const override { return inner_.swapChainSize(); }
        rhi::SurfaceTransform swapChainTransform() const override { return inner_.swapChainTransform(); }
        platform::PixelSize swapChainWindowSize() const override { return inner_.swapChainWindowSize(); }
        rhi::DepthFormat depthFormat() const override { return inner_.depthFormat(); }
        uint32_t sampleCount() const override { return inner_.sampleCount(); }
        uint32_t bufferOffsetAlignment() const override { return inner_.bufferOffsetAlignment(); }
        uint64_t framesBegun() const override { return inner_.framesBegun(); }
        uint64_t framesFinished() const override { return inner_.framesFinished(); }

    private:
        template <typename Tag>
        void destroyUncounted(const rhi::Handle<Tag> handle)
        {
            const PausableCount::Pause pause(count);
            inner_.destroy(handle);
        }

        rhi::Device &inner_;
        UncountedCommandList commands_{count};
    };

    // Draws the frame, which must be presented, and gives the allocations made, what the renderer's device made aside.
    [[nodiscard]] inline size_t allocationsOf(UncountedDevice &device, Renderer &renderer, const RenderList &list,
                                              const std::span<const RenderToTextureAction> actions = {})
    {
        bool presented = false;
        const size_t made = device.count.during([&] {
            presented = renderer.render(list, actions).value_or(FrameResult::Skipped) == FrameResult::Presented;
        });
        EXPECT_TRUE(presented);
        return made;
    }
} // namespace ngen::renderer::tests
