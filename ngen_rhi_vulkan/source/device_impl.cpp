// Spec: rhi-vulkan. Behaviour changes go through it.
#include "device_impl.h"

#include "device_selection.h"
#include "surface.h"
#include "vulkan_result.h"

#include <algorithm>
#include <array>
#include <cstring>
#include <string>
#include <utility>
#include <variant>

namespace ngen::rhi::vulkan
{
    namespace
    {
        constexpr uint32_t kSpirvMagic = 0x07230203;

        // Used for pipelines created while there is no swap chain.
        constexpr VkFormat kDefaultColorFormat = VK_FORMAT_B8G8R8A8_UNORM;

        std::unexpected<ngen::Error> invalid(std::string message)
        {
            return std::unexpected(makeError(ErrorCode::InvalidArgument, std::move(message)));
        }

        bool isZero(const ngen::platform::PixelSize size)
        {
            return size.width == 0 || size.height == 0;
        }
    } // namespace

    std::expected<std::unique_ptr<DeviceImpl>, ngen::Error> DeviceImpl::create(const DeviceDescription &description,
                                                                               const WindowSupport windowSupport)
    {
        constexpr std::array<uint32_t, 4> sampleCounts = {1, 2, 4, 8};
        if (std::ranges::find(sampleCounts, description.sampleCount) == sampleCounts.end())
        {
            return invalid("DeviceDescription.sampleCount is " + std::to_string(description.sampleCount) +
                           ", not 1, 2, 4 or 8");
        }

        auto context = VulkanContext::create(description.applicationName, description.enableValidation,
                                             windowSupport == WindowSupport::Expected, description.messageSink,
                                             description.sampleCount);
        if (!context)
        {
            return std::unexpected(std::move(context.error()));
        }

        auto pipelineCache = PipelineCache::create(**context, description.pipelineCache);
        if (!pipelineCache)
        {
            return std::unexpected(std::move(pipelineCache.error()));
        }

        std::unique_ptr<DeviceImpl> device(new DeviceImpl(std::move(*context), std::move(*pipelineCache)));
        if (auto created = device->createFrameSlots(); !created)
        {
            return std::unexpected(std::move(created.error()));
        }
        if (auto created = device->createUploader(); !created)
        {
            return std::unexpected(std::move(created.error()));
        }
        return device;
    }

    DeviceImpl::DeviceImpl(std::unique_ptr<VulkanContext> context, PipelineCache pipelineCache)
        : context_(std::move(context)), pipelineCache_(std::move(pipelineCache)),
          renderPasses_(std::make_unique<RenderPassCache>(context_->device(), toVulkan(context_->depthFormat()),
                                                          context_->sampleCount())),
          setLayouts_(std::make_unique<SetLayoutCache>(context_->device())),
          descriptorPools_(std::make_unique<DescriptorPools>(context_->device())),
          commandList_(std::make_unique<VulkanCommandList>(*this))
    {
    }

    DeviceImpl::~DeviceImpl()
    {
        (void)waitForGpu();

        // commandList_ is declared last though created in the constructor, so it is reset first. The swap chain goes
        // before its surface. The surface and frame slots are raw handles, so they are released here. The members
        // then release the rest in reverse declaration order (see the member list in the header).
        commandList_.reset();
        destroySwapChainAndSurface();
        destroyFrameSlots();
    }

    std::expected<void, ngen::Error> DeviceImpl::createFrameSlots()
    {
        const VkDevice device = context_->device();
        for (FrameSlot &slot : slots_)
        {
            VkCommandPoolCreateInfo poolInfo{};
            poolInfo.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO;
            poolInfo.flags = VK_COMMAND_POOL_CREATE_TRANSIENT_BIT;
            poolInfo.queueFamilyIndex = context_->queueFamily();
            if (const VkResult result = vkCreateCommandPool(device, &poolInfo, nullptr, &slot.commandPool);
                result != VK_SUCCESS)
            {
                slot.commandPool = VK_NULL_HANDLE;
                return std::unexpected(vulkanError("vkCreateCommandPool", result));
            }

            VkCommandBufferAllocateInfo bufferInfo{};
            bufferInfo.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
            bufferInfo.commandPool = slot.commandPool;
            bufferInfo.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
            bufferInfo.commandBufferCount = 1;
            if (const VkResult result = vkAllocateCommandBuffers(device, &bufferInfo, &slot.commandBuffer);
                result != VK_SUCCESS)
            {
                slot.commandBuffer = VK_NULL_HANDLE;
                return std::unexpected(vulkanError("vkAllocateCommandBuffers", result));
            }

            VkSemaphoreCreateInfo semaphoreInfo{};
            semaphoreInfo.sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO;
            if (const VkResult result = vkCreateSemaphore(device, &semaphoreInfo, nullptr, &slot.imageAvailable);
                result != VK_SUCCESS)
            {
                slot.imageAvailable = VK_NULL_HANDLE;
                return std::unexpected(vulkanError("vkCreateSemaphore", result));
            }

            // Signalled, so the first wait on each slot returns at once.
            VkFenceCreateInfo fenceInfo{};
            fenceInfo.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO;
            fenceInfo.flags = VK_FENCE_CREATE_SIGNALED_BIT;
            if (const VkResult result = vkCreateFence(device, &fenceInfo, nullptr, &slot.inFlight);
                result != VK_SUCCESS)
            {
                slot.inFlight = VK_NULL_HANDLE;
                return std::unexpected(vulkanError("vkCreateFence", result));
            }
        }
        return {};
    }

    std::expected<void, ngen::Error> DeviceImpl::createUploader()
    {
        auto uploader =
            Uploader::create(context_->device(), context_->queue(), context_->queueFamily(), context_->allocator());
        if (!uploader)
        {
            return std::unexpected(std::move(uploader.error()));
        }
        uploader_.emplace(std::move(*uploader));
        return {};
    }

    void DeviceImpl::destroyFrameSlots()
    {
        const VkDevice device = context_->device();
        for (auto slot = slots_.rbegin(); slot != slots_.rend(); ++slot)
        {
            if (slot->inFlight != VK_NULL_HANDLE)
            {
                vkDestroyFence(device, slot->inFlight, nullptr);
            }
            if (slot->imageAvailable != VK_NULL_HANDLE)
            {
                vkDestroySemaphore(device, slot->imageAvailable, nullptr);
            }
            // Destroying the pool frees its command buffer.
            if (slot->commandPool != VK_NULL_HANDLE)
            {
                vkDestroyCommandPool(device, slot->commandPool, nullptr);
            }
            *slot = FrameSlot{};
        }
    }

    void DeviceImpl::report(const Severity severity, const std::string_view message) const
    {
        context_->report(severity, message);
    }

    const VulkanContext &DeviceImpl::context() const
    {
        return *context_;
    }

    RenderPassCache &DeviceImpl::renderPasses()
    {
        return *renderPasses_;
    }

    Buffer *DeviceImpl::findBuffer(const BufferHandle buffer)
    {
        return buffers_.get(buffer);
    }

    Pipeline *DeviceImpl::findPipeline(const PipelineHandle pipeline)
    {
        return pipelines_.get(pipeline);
    }

    BindGroup *DeviceImpl::findBindGroup(const BindGroupHandle group)
    {
        return bindGroups_.get(group);
    }

    std::expected<BufferHandle, ngen::Error> DeviceImpl::createBuffer(const BufferDescription &description)
    {
        if (auto valid = validate(description); !valid)
        {
            return std::unexpected(std::move(valid.error()));
        }
        auto buffer = Buffer::create(context_->allocator(), description);
        if (!buffer)
        {
            return std::unexpected(std::move(buffer.error()));
        }
        return buffers_.insert(std::move(*buffer));
    }

    std::expected<void, ngen::Error> DeviceImpl::writeBuffer(const BufferHandle buffer, const uint64_t offset,
                                                             const std::span<const std::byte> data)
    {
        Buffer *const target = buffers_.get(buffer);
        if (target == nullptr)
        {
            return invalid("writeBuffer: the buffer handle is null or stale");
        }
        return target->write(offset, data);
    }

    std::expected<ShaderHandle, ngen::Error> DeviceImpl::createShader(const ShaderDescription &description)
    {
        if (auto valid = validate(description); !valid)
        {
            return std::unexpected(std::move(valid.error()));
        }

        const std::span<const std::byte> bytecode = description.bytecode;
        if (bytecode.size() % sizeof(uint32_t) != 0)
        {
            return invalid("ShaderDescription.bytecode is not SPIR-V: its size is not a multiple of 4 bytes");
        }
        std::vector<uint32_t> code(bytecode.size() / sizeof(uint32_t));
        std::memcpy(code.data(), bytecode.data(), bytecode.size());
        if (code.front() != kSpirvMagic)
        {
            return invalid("ShaderDescription.bytecode is not SPIR-V: it does not start with the SPIR-V magic number");
        }
        return shaders_.insert(VulkanShader{std::move(code)});
    }

    std::expected<PipelineHandle, ngen::Error> DeviceImpl::createPipeline(const GraphicsPipelineDescription &description)
    {
        if (auto valid = validate(description); !valid)
        {
            return std::unexpected(std::move(valid.error()));
        }
        const VulkanShader *const vertex = shaders_.get(description.vertex.shader);
        if (vertex == nullptr)
        {
            return invalid("GraphicsPipelineDescription.vertex.shader is a null or stale handle");
        }
        const VulkanShader *const fragment = shaders_.get(description.fragment.shader);
        if (fragment == nullptr)
        {
            return invalid("GraphicsPipelineDescription.fragment.shader is a null or stale handle");
        }
        if (description.polygonMode == PolygonMode::Line && !context_->fillModeNonSolid())
        {
            return std::unexpected(makeError(ErrorCode::Unsupported,
                                             "GraphicsPipelineDescription.polygonMode Line needs the "
                                             "fillModeNonSolid feature, which this device lacks"));
        }
        if (auto supported = checkCubeArraySupport(description.groups, context_->imageCubeArray()); !supported)
        {
            return std::unexpected(std::move(supported.error()));
        }

        std::array<VkDescriptorSetLayout, kBindingSlotCount> setLayouts{};
        for (size_t slot = 0; slot < setLayouts.size(); ++slot)
        {
            const auto setLayout = setLayouts_->get(description.groups[slot]);
            if (!setLayout)
            {
                return std::unexpected(setLayout.error());
            }
            setLayouts[slot] = *setLayout;
        }

        const VkFormat format = swapChain_ != nullptr ? swapChain_->format() : kDefaultColorFormat;
        auto pipeline = Pipeline::create(context_->device(), *renderPasses_, description, *vertex, *fragment,
                                         setLayouts, pipelineCache_.get(), format);
        if (!pipeline)
        {
            return std::unexpected(std::move(pipeline.error()));
        }
        return pipelines_.insert(std::move(*pipeline));
    }

    std::expected<TextureHandle, ngen::Error> DeviceImpl::createTexture(const TextureDescription &description)
    {
        if (auto valid = validate(description); !valid)
        {
            return std::unexpected(std::move(valid.error()));
        }
        if (auto supported = checkCubeArraySupport(description, context_->imageCubeArray()); !supported)
        {
            return std::unexpected(std::move(supported.error()));
        }
        auto texture = Texture::create(context_->device(), context_->allocator(), description);
        if (!texture)
        {
            return std::unexpected(std::move(texture.error()));
        }
        // Frames being recorded are not submitted yet, so this upload's submit comes first on the queue.
        if (auto cleared = uploader_->clear(*texture); !cleared)
        {
            return frameFailure(std::move(cleared.error()));
        }
        return textures_.insert(std::move(*texture));
    }

    std::expected<void, ngen::Error> DeviceImpl::writeTexture(const TextureHandle texture,
                                                              const std::span<const std::byte> pixels)
    {
        const Texture *const target = textures_.get(texture);
        if (target == nullptr)
        {
            return invalid("writeTexture: the texture handle is null or stale");
        }
        if (const uint64_t expected = textureBytes(target->description()); pixels.size() != expected)
        {
            return invalid("writeTexture: pixels is " + std::to_string(pixels.size()) +
                           " bytes, but the texture's textureBytes is " + std::to_string(expected));
        }

        // No frame in flight may sample the texture while it is in TRANSFER_DST_OPTIMAL.
        if (auto waited = waitForGpu(); !waited)
        {
            return frameFailure(std::move(waited.error()));
        }
        if (auto written = uploader_->write(*target, pixels); !written)
        {
            return frameFailure(std::move(written.error()));
        }
        return {};
    }

    std::expected<SamplerHandle, ngen::Error> DeviceImpl::createSampler(const SamplerDescription &description)
    {
        auto sampler = Sampler::create(context_->device(), description);
        if (!sampler)
        {
            return std::unexpected(std::move(sampler.error()));
        }
        return samplers_.insert(std::move(*sampler));
    }

    std::expected<BindGroupHandle, ngen::Error> DeviceImpl::createBindGroup(const BindGroupDescription &description)
    {
        if (auto valid = validate(description); !valid)
        {
            return std::unexpected(std::move(valid.error()));
        }

        std::vector<DescriptorWrite> writes;
        writes.reserve(description.entries.size());
        for (const BindGroupEntry &entry : description.entries)
        {
            // validate has found the entry's binding in the layout.
            const auto binding =
                std::ranges::find(description.layout.bindings, entry.binding, &LayoutBinding::binding);
            auto write = std::visit(
                [this, &binding](const auto &resource) { return descriptorWrite(*binding, resource); },
                entry.resource);
            if (!write)
            {
                return std::unexpected(std::move(write.error()));
            }
            write->element = entry.element;
            writes.push_back(std::move(*write));
        }

        const auto setLayout = setLayouts_->get(description.layout);
        if (!setLayout)
        {
            return std::unexpected(setLayout.error());
        }
        // Nothing being recorded can use the new set yet, so it is written at once, whether or not a frame is open.
        auto group = BindGroup::create(context_->device(), *descriptorPools_, *setLayout, description,
                                       std::move(writes));
        if (!group)
        {
            return std::unexpected(std::move(group.error()));
        }
        return bindGroups_.insert(std::move(*group));
    }

    std::expected<DescriptorWrite, ngen::Error> DeviceImpl::descriptorWrite(const LayoutBinding &binding,
                                                                            const BufferHandle buffer) const
    {
        // A null or stale handle is reported by the range's check, whatever its size.
        const Buffer *const target = buffers_.get(buffer);
        return descriptorWrite(binding, BufferRange{buffer, 0, target != nullptr ? target->size() : 0});
    }

    std::expected<const Buffer *, ngen::Error> DeviceImpl::boundBuffer(const LayoutBinding &binding,
                                                                       const BufferRange &range) const
    {
        const Buffer *const target = buffers_.get(range.buffer);
        if (target == nullptr)
        {
            return invalid("BindGroupDescription.entries: binding " + std::to_string(binding.binding) +
                           " names a null or stale BufferHandle");
        }
        if (auto inside = validate(range, binding, target->usage(), target->size(), bufferOffsetAlignment()); !inside)
        {
            return std::unexpected(std::move(inside.error()));
        }
        return target;
    }

    std::expected<DescriptorWrite, ngen::Error> DeviceImpl::descriptorWrite(const LayoutBinding &binding,
                                                                            const BufferRange &range) const
    {
        const auto target = boundBuffer(binding, range);
        if (!target)
        {
            return std::unexpected(target.error());
        }
        // The limit is on what the descriptor covers, not on the buffer it lies in. A storage buffer's is
        // kMaxStorageRange, which validate has checked.
        if (binding.kind == BindingKind::UniformBuffer && range.size > context_->limits().maxUniformBufferRange)
        {
            return invalid("BindGroupDescription.entries: binding " + std::to_string(binding.binding) + " binds " +
                           std::to_string(range.size) + " bytes, past the device's maxUniformBufferRange of " +
                           std::to_string(context_->limits().maxUniformBufferRange));
        }
        DescriptorWrite write;
        write.binding = binding.binding;
        write.type = toDescriptorType(binding.kind);
        write.buffer = VkDescriptorBufferInfo{(*target)->handle(), range.offset, range.size};
        return write;
    }

    std::expected<DescriptorWrite, ngen::Error> DeviceImpl::descriptorWrite(const LayoutBinding &binding,
                                                                            const TexelBuffer &texels) const
    {
        const auto target = boundBuffer(binding, texels.range);
        if (!target)
        {
            return std::unexpected(target.error());
        }
        auto view = BufferView::create(context_->device(), (*target)->handle(), texels.format, texels.range.offset,
                                       texels.range.size);
        if (!view)
        {
            return std::unexpected(std::move(view.error()));
        }
        DescriptorWrite write;
        write.binding = binding.binding;
        write.type = toDescriptorType(binding.kind);
        write.view = std::move(*view);
        return write;
    }

    std::expected<DescriptorWrite, ngen::Error> DeviceImpl::descriptorWrite(const LayoutBinding &binding,
                                                                            const TextureHandle texture) const
    {
        const Texture *const target = textures_.get(texture);
        if (target == nullptr)
        {
            return invalid("BindGroupDescription.entries: binding " + std::to_string(binding.binding) +
                           " names a null or stale TextureHandle");
        }
        if (auto fits = validate(target->description(), binding); !fits)
        {
            return std::unexpected(std::move(fits.error()));
        }
        // Between uploads a texture is in SHADER_READ_ONLY_OPTIMAL, the only layout it is sampled in.
        DescriptorWrite write;
        write.binding = binding.binding;
        write.type = toDescriptorType(binding.kind);
        write.image = VkDescriptorImageInfo{VK_NULL_HANDLE, target->view(), VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
        return write;
    }

    std::expected<DescriptorWrite, ngen::Error> DeviceImpl::descriptorWrite(const LayoutBinding &binding,
                                                                            const SamplerHandle sampler) const
    {
        const Sampler *const target = samplers_.get(sampler);
        if (target == nullptr)
        {
            return invalid("BindGroupDescription.entries: binding " + std::to_string(binding.binding) +
                           " names a null or stale SamplerHandle");
        }
        DescriptorWrite write;
        write.binding = binding.binding;
        write.type = toDescriptorType(binding.kind);
        write.image = VkDescriptorImageInfo{target->handle(), VK_NULL_HANDLE, VK_IMAGE_LAYOUT_UNDEFINED};
        return write;
    }

    bool DeviceImpl::isLive(const BufferHandle buffer) const
    {
        return buffers_.get(buffer) != nullptr;
    }

    bool DeviceImpl::isLive(const TextureHandle texture) const
    {
        return textures_.get(texture) != nullptr;
    }

    bool DeviceImpl::isLive(const SamplerHandle sampler) const
    {
        return samplers_.get(sampler) != nullptr;
    }

    void DeviceImpl::destroy(const BindGroupHandle group)
    {
        bindGroups_.retire(group, framesBegun_);
    }

    void DeviceImpl::destroy(const TextureHandle texture)
    {
        textures_.retire(texture, framesBegun_);
    }

    void DeviceImpl::destroy(const SamplerHandle sampler)
    {
        samplers_.retire(sampler, framesBegun_);
    }

    void DeviceImpl::destroy(const BufferHandle buffer)
    {
        buffers_.retire(buffer, framesBegun_);
    }

    void DeviceImpl::destroy(const ShaderHandle shader)
    {
        // A shader is only bytecode, which no frame uses (pipelines keep their own copy), so it goes at once.
        (void)shaders_.remove(shader);
    }

    void DeviceImpl::destroy(const PipelineHandle pipeline)
    {
        pipelines_.retire(pipeline, framesBegun_);
    }

    std::expected<void, ngen::Error> DeviceImpl::waitForGpu()
    {
        if (const VkResult result = vkDeviceWaitIdle(context_->device()); result != VK_SUCCESS)
        {
            if (result == VK_ERROR_DEVICE_LOST)
            {
                deviceLost_ = true;
            }
            return std::unexpected(vulkanError("vkDeviceWaitIdle", result));
        }
        for (FrameSlot &slot : slots_)
        {
            slot.executing = false;
        }
        // Nothing submitted is still running, so every frame but one being recorded is finished, one whose endFrame
        // failed included.
        framesFinished_ = recording_ ? framesBegun_ - 1 : framesBegun_;
        return {};
    }

    void DeviceImpl::freeFinishedResources()
    {
        // Frames finish in submission order on the one queue; the oldest still executing bounds what is done.
        uint64_t finishedThrough = framesBegun_;
        for (FrameSlot &slot : slots_)
        {
            if (!slot.executing)
            {
                continue;
            }
            const VkResult status = vkGetFenceStatus(context_->device(), slot.inFlight);
            if (status == VK_SUCCESS)
            {
                slot.executing = false;
                continue;
            }
            if (status == VK_ERROR_DEVICE_LOST)
            {
                deviceLost_ = true;
            }
            finishedThrough = std::min(finishedThrough, slot.frameNumber - 1);
        }
        // A slot submitted again after a failed beginFrame holds the number of a frame already seen to finish.
        framesFinished_ = std::max(framesFinished_, finishedThrough);
        bindGroups_.freeFinished(framesFinished_);
        pipelines_.freeFinished(framesFinished_);
        buffers_.freeFinished(framesFinished_);
        textures_.freeFinished(framesFinished_);
        samplers_.freeFinished(framesFinished_);
    }

    std::expected<VkSurfaceKHR, ngen::Error> DeviceImpl::createPresentableSurface(
        const ngen::platform::NativeWindow &window)
    {
        auto surface = createSurface(context_->instance(), window);
        if (!surface)
        {
            return surface;
        }

        VkBool32 supported = VK_FALSE;
        const VkResult result = vkGetPhysicalDeviceSurfaceSupportKHR(context_->physicalDevice(),
                                                                     context_->queueFamily(), *surface, &supported);
        if (result != VK_SUCCESS || supported != VK_TRUE)
        {
            vkDestroySurfaceKHR(context_->instance(), *surface, nullptr);
            if (result != VK_SUCCESS)
            {
                return std::unexpected(vulkanError("vkGetPhysicalDeviceSurfaceSupportKHR", result));
            }
            return std::unexpected(makeError(ErrorCode::Unsupported,
                                             "the device's queue family cannot present to this window's surface"));
        }
        return surface;
    }

    std::expected<void, ngen::Error> DeviceImpl::recreateSwapChain()
    {
        if (auto waited = waitForGpu(); !waited)
        {
            return waited;
        }
        recreatePending_ = false;
        if (isZero(windowSize_))
        {
            swapChain_.reset();
            return {};
        }

        // The old swap chain is retired by the call whether or not it succeeds, so it goes either way.
        auto next = SwapChain::create(*context_, *renderPasses_, surface_, windowSize_, swapChain_.get());
        swapChain_.reset();
        if (!next)
        {
            return std::unexpected(std::move(next.error()));
        }
        swapChain_ = std::move(*next);
        return {};
    }

    void DeviceImpl::destroySwapChainAndSurface()
    {
        swapChain_.reset();
        if (surface_ != VK_NULL_HANDLE)
        {
            vkDestroySurfaceKHR(context_->instance(), surface_, nullptr);
            surface_ = VK_NULL_HANDLE;
        }
        recreatePending_ = false;
    }

    std::unexpected<ngen::Error> DeviceImpl::frameFailure(ngen::Error error)
    {
        if (error.code == ErrorCode::DeviceLost)
        {
            deviceLost_ = true;
        }
        else if (error.code == ErrorCode::SurfaceLost)
        {
            // Frames in flight finish before their swap chain goes.
            (void)waitForGpu();
            destroySwapChainAndSurface();
            surfaceLost_ = true;
        }
        return std::unexpected(std::move(error));
    }

    std::expected<void, ngen::Error> DeviceImpl::attachWindow(const ngen::platform::NativeWindow &window,
                                                              const ngen::platform::PixelSize size)
    {
        if (attached_)
        {
            return invalid("attachWindow: the device already has a swap chain");
        }
        if (!context_->windowExpected())
        {
            return std::unexpected(makeError(ErrorCode::Unsupported,
                                             "attachWindow: the device was created with WindowSupport::None"));
        }

        auto surface = createPresentableSurface(window);
        if (!surface)
        {
            return std::unexpected(std::move(surface.error()));
        }
        surface_ = *surface;
        windowSize_ = size;
        if (auto created = recreateSwapChain(); !created)
        {
            destroySwapChainAndSurface();
            return created;
        }
        attached_ = true;
        suspended_ = false;
        surfaceLost_ = false;
        return {};
    }

    void DeviceImpl::onResized(const ngen::platform::PixelSize size)
    {
        if (!attached_)
        {
            return;
        }
        windowSize_ = size;
        // With no swap chain, beginFrame makes one for the first non-zero size.
        if (swapChain_ != nullptr)
        {
            if (size != swapChainWindowSize())
            {
                recreatePending_ = true;
            }
        }
    }

    void DeviceImpl::suspend()
    {
        (void)waitForGpu();
        destroySwapChainAndSurface();
        suspended_ = true;
    }

    void DeviceImpl::onSuspended()
    {
        if (!attached_)
        {
            return;
        }
        if (recording_)
        {
            // The frame being recorded still uses the swap chain; endFrame suspends once it is submitted.
            suspendAfterFrame_ = true;
            return;
        }
        suspend();
    }

    std::expected<void, ngen::Error> DeviceImpl::onResumed(const ngen::platform::NativeWindow &window,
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

        // Handles from before a suspension are invalid, so whatever surface remains is replaced.
        suspend();

        auto surface = createPresentableSurface(window);
        if (!surface)
        {
            return std::unexpected(std::move(surface.error()));
        }
        surface_ = *surface;
        windowSize_ = size;
        if (auto created = recreateSwapChain(); !created)
        {
            destroySwapChainAndSurface();
            return created;
        }
        suspended_ = false;
        surfaceLost_ = false;
        return {};
    }

    std::expected<CommandList *, ngen::Error> DeviceImpl::beginFrame()
    {
        if (recording_)
        {
            report(Severity::Error, "beginFrame: a frame is already being recorded");
            return invalid("beginFrame: a frame is already being recorded");
        }

        freeFinishedResources();

        if (deviceLost_)
        {
            return std::unexpected(makeError(ErrorCode::DeviceLost, "beginFrame: the device was lost"));
        }
        if (!attached_ || suspended_ || surfaceLost_ || surface_ == VK_NULL_HANDLE)
        {
            return nullptr;
        }
        if (recreatePending_ || (swapChain_ == nullptr && !isZero(windowSize_)))
        {
            if (auto recreated = recreateSwapChain(); !recreated)
            {
                return frameFailure(std::move(recreated.error()));
            }
        }
        if (swapChain_ == nullptr)
        {
            return nullptr;
        }

        const VkDevice device = context_->device();
        FrameSlot &slot = slots_[slotIndex_];

        // The slot's command buffer and semaphore are reused only once its last frame has finished.
        if (const VkResult result = vkWaitForFences(device, 1, &slot.inFlight, VK_TRUE, UINT64_MAX);
            result != VK_SUCCESS)
        {
            return frameFailure(vulkanError("vkWaitForFences", result));
        }
        slot.executing = false;
        // The slot's frame, and so every one before it, has finished.
        framesFinished_ = std::max(framesFinished_, slot.frameNumber);

        // An out-of-date swap chain is recreated and the acquire tried once more; a suboptimal one still
        // renders this frame.
        bool acquired = false;
        for (int attempt = 0; attempt < 2 && !acquired; ++attempt)
        {
            const VkResult result = vkAcquireNextImageKHR(device, swapChain_->handle(), UINT64_MAX,
                                                          slot.imageAvailable, VK_NULL_HANDLE, &imageIndex_);
            if (result == VK_SUCCESS || result == VK_SUBOPTIMAL_KHR)
            {
                acquired = true;
            }
            else if (result == VK_ERROR_OUT_OF_DATE_KHR)
            {
                if (auto recreated = recreateSwapChain(); !recreated)
                {
                    return frameFailure(std::move(recreated.error()));
                }
                if (swapChain_ == nullptr)
                {
                    return nullptr;
                }
            }
            else
            {
                return frameFailure(vulkanError("vkAcquireNextImageKHR", result));
            }
        }
        if (!acquired)
        {
            recreatePending_ = true;
            return nullptr;
        }

        // An earlier frame from the other slot may still be rendering to this image.
        SwapChainImageResources &image = swapChain_->images()[imageIndex_];
        if (image.inFlight != VK_NULL_HANDLE && image.inFlight != slot.inFlight)
        {
            if (const VkResult result = vkWaitForFences(device, 1, &image.inFlight, VK_TRUE, UINT64_MAX);
                result != VK_SUCCESS)
            {
                return abandonAcquiredImage(slot, vulkanError("vkWaitForFences", result));
            }
        }
        image.inFlight = slot.inFlight;

        if (const VkResult result = vkResetCommandPool(device, slot.commandPool, 0); result != VK_SUCCESS)
        {
            return abandonAcquiredImage(slot, vulkanError("vkResetCommandPool", result));
        }
        VkCommandBufferBeginInfo beginInfo{};
        beginInfo.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
        beginInfo.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
        if (const VkResult result = vkBeginCommandBuffer(slot.commandBuffer, &beginInfo); result != VK_SUCCESS)
        {
            return abandonAcquiredImage(slot, vulkanError("vkBeginCommandBuffer", result));
        }

        ++framesBegun_;
        slot.frameNumber = framesBegun_;
        recording_ = true;
        commandList_->begin(FrameTarget{slot.commandBuffer, &image, swapChain_->multisampledImage(),
                                        swapChain_->depthImage(), swapChain_->format(), swapChain_->extent()});
        return commandList_.get();
    }

    std::expected<void, ngen::Error> DeviceImpl::endFrame()
    {
        if (!recording_)
        {
            report(Severity::Error, "endFrame: no frame is being recorded");
            return invalid("endFrame: no frame is being recorded");
        }
        recording_ = false;

        FrameSlot &slot = slots_[slotIndex_];
        SwapChainImageResources &image = swapChain_->images()[imageIndex_];
        commandList_->finish();
        auto outcome = submitAndPresent(slot, image);

        slotIndex_ = (slotIndex_ + 1) % kMaxFramesInFlight;
        if (suspendAfterFrame_)
        {
            suspendAfterFrame_ = false;
            suspend();
        }
        return outcome;
    }

    std::expected<void, ngen::Error> DeviceImpl::submitAndPresent(FrameSlot &slot,
                                                                  SwapChainImageResources &image)
    {
        const VkDevice device = context_->device();
        if (const VkResult result = vkEndCommandBuffer(slot.commandBuffer); result != VK_SUCCESS)
        {
            return abandonAcquiredImage(slot, vulkanError("vkEndCommandBuffer", result));
        }

        const VkPipelineStageFlags waitStage = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
        VkSubmitInfo submitInfo{};
        submitInfo.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
        submitInfo.waitSemaphoreCount = 1;
        submitInfo.pWaitSemaphores = &slot.imageAvailable;
        submitInfo.pWaitDstStageMask = &waitStage;
        submitInfo.commandBufferCount = 1;
        submitInfo.pCommandBuffers = &slot.commandBuffer;
        submitInfo.signalSemaphoreCount = 1;
        submitInfo.pSignalSemaphores = &image.renderFinished;

        // Reset only now, immediately before the submit that signals it, so no wait can find it unsignalled
        // with nothing to signal it.
        if (const VkResult result = vkResetFences(device, 1, &slot.inFlight); result != VK_SUCCESS)
        {
            return abandonAcquiredImage(slot, vulkanError("vkResetFences", result));
        }
        if (const VkResult result = vkQueueSubmit(context_->queue(), 1, &submitInfo, slot.inFlight);
            result != VK_SUCCESS)
        {
            return abandonAcquiredImage(slot, vulkanError("vkQueueSubmit", result));
        }
        slot.executing = true;

        VkSwapchainKHR swapChain = swapChain_->handle();
        VkPresentInfoKHR presentInfo{};
        presentInfo.sType = VK_STRUCTURE_TYPE_PRESENT_INFO_KHR;
        presentInfo.waitSemaphoreCount = 1;
        presentInfo.pWaitSemaphores = &image.renderFinished;
        presentInfo.swapchainCount = 1;
        presentInfo.pSwapchains = &swapChain;
        presentInfo.pImageIndices = &imageIndex_;

        const VkResult result = vkQueuePresentKHR(context_->queue(), &presentInfo);
        if (result == VK_SUCCESS)
        {
            return {};
        }
        if (result == VK_SUBOPTIMAL_KHR || result == VK_ERROR_OUT_OF_DATE_KHR)
        {
            recreatePending_ = true;
            return {};
        }
        return frameFailure(vulkanError("vkQueuePresentKHR", result));
    }

    std::unexpected<ngen::Error> DeviceImpl::abandonAcquiredImage(FrameSlot &slot, ngen::Error error)
    {
        if (error.code != ErrorCode::DeviceLost)
        {
            // The acquired image is never presented, so only a new swap chain releases it.
            recreatePending_ = true;

            // Nothing waits on the slot's semaphore, which the acquire signalled, and nothing will signal its
            // fence; an empty batch does both, so the slot can be used again. The fence is reset immediately
            // before that submit if it is still signalled (the failure came before the frame's own reset).
            bool fenceReady = true;
            if (vkGetFenceStatus(context_->device(), slot.inFlight) == VK_SUCCESS)
            {
                fenceReady = vkResetFences(context_->device(), 1, &slot.inFlight) == VK_SUCCESS;
            }
            const VkPipelineStageFlags waitStage = VK_PIPELINE_STAGE_ALL_COMMANDS_BIT;
            VkSubmitInfo submitInfo{};
            submitInfo.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
            submitInfo.waitSemaphoreCount = 1;
            submitInfo.pWaitSemaphores = &slot.imageAvailable;
            submitInfo.pWaitDstStageMask = &waitStage;
            if (fenceReady && vkQueueSubmit(context_->queue(), 1, &submitInfo, slot.inFlight) == VK_SUCCESS)
            {
                slot.executing = true;
            }
            else
            {
                // The queue accepts no work, so the semaphore stays signalled and the fence may never signal;
                // the device is treated as lost rather than let the next beginFrame wait forever.
                deviceLost_ = true;
            }
        }
        return frameFailure(std::move(error));
    }

    ngen::platform::PixelSize DeviceImpl::swapChainSize() const
    {
        if (swapChain_ == nullptr)
        {
            return ngen::platform::PixelSize{0, 0};
        }
        const VkExtent2D extent = swapChain_->extent();
        return ngen::platform::PixelSize{extent.width, extent.height};
    }

    SurfaceTransform DeviceImpl::swapChainTransform() const
    {
        return swapChain_ != nullptr ? swapChain_->transform() : SurfaceTransform::Identity;
    }

    ngen::platform::PixelSize DeviceImpl::swapChainWindowSize() const
    {
        if (swapChain_ == nullptr)
        {
            return ngen::platform::PixelSize{0, 0};
        }
        return rotateSize(swapChainSize(), swapChain_->transform());
    }

    DepthFormat DeviceImpl::depthFormat() const
    {
        return context_->depthFormat();
    }

    uint32_t DeviceImpl::sampleCount() const
    {
        return context_->sampleCount();
    }

    std::expected<std::vector<std::byte>, ngen::Error> DeviceImpl::pipelineCacheData() const
    {
        return pipelineCache_.data();
    }

    void DeviceImpl::waitIdle()
    {
        (void)waitForGpu();
    }

    uint32_t DeviceImpl::bufferOffsetAlignment() const
    {
        // Each limit is a power of two, so the largest is a multiple of all three.
        const VkPhysicalDeviceLimits &limits = context_->limits();
        return static_cast<uint32_t>(std::max({limits.minUniformBufferOffsetAlignment,
                                               limits.minStorageBufferOffsetAlignment,
                                               limits.minTexelBufferOffsetAlignment}));
    }

    uint64_t DeviceImpl::framesBegun() const
    {
        return framesBegun_;
    }

    uint64_t DeviceImpl::framesFinished() const
    {
        return framesFinished_;
    }
} // namespace ngen::rhi::vulkan
