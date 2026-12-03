// Spec: rhi-vulkan. Behaviour changes go through it.
#include "bind_group.h"

#include "vulkan_result.h"

#include <array>
#include <utility>

namespace ngen::rhi::vulkan
{
    namespace
    {
        constexpr uint32_t kSetsPerPool = 256;
        constexpr uint32_t kDescriptorsPerKindPerPool = 256;

        VkDescriptorType toVulkan(const BindingKind kind)
        {
            switch (kind)
            {
            case BindingKind::UniformBuffer:
                return VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
            case BindingKind::SampledTexture:
                return VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE;
            case BindingKind::Sampler:
                break;
            }
            return VK_DESCRIPTOR_TYPE_SAMPLER;
        }
    } // namespace

    SetLayoutCache::SetLayoutCache(const VkDevice device) : device_(device)
    {
    }

    SetLayoutCache::~SetLayoutCache()
    {
        for (auto entry = entries_.rbegin(); entry != entries_.rend(); ++entry)
        {
            vkDestroyDescriptorSetLayout(device_, entry->setLayout, nullptr);
        }
    }

    std::expected<VkDescriptorSetLayout, ngen::Error> SetLayoutCache::get(const BindGroupLayout &layout)
    {
        for (const Entry &entry : entries_)
        {
            if (entry.layout == layout)
            {
                return entry.setLayout;
            }
        }

        std::vector<VkDescriptorSetLayoutBinding> bindings;
        bindings.reserve(layout.bindings.size());
        for (const LayoutBinding &binding : layout.bindings)
        {
            bindings.push_back(
                VkDescriptorSetLayoutBinding{binding.binding, toVulkan(binding.kind), 1, kBindingStages, nullptr});
        }

        VkDescriptorSetLayoutCreateInfo info{};
        info.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
        info.bindingCount = static_cast<uint32_t>(bindings.size());
        info.pBindings = bindings.data();

        VkDescriptorSetLayout setLayout = VK_NULL_HANDLE;
        if (const VkResult result = vkCreateDescriptorSetLayout(device_, &info, nullptr, &setLayout);
            result != VK_SUCCESS)
        {
            return std::unexpected(vulkanError("vkCreateDescriptorSetLayout", result));
        }
        entries_.push_back(Entry{layout, setLayout});
        return setLayout;
    }

    DescriptorPools::DescriptorPools(const VkDevice device) : device_(device)
    {
    }

    DescriptorPools::~DescriptorPools()
    {
        for (auto pool = pools_.rbegin(); pool != pools_.rend(); ++pool)
        {
            vkDestroyDescriptorPool(device_, *pool, nullptr);
        }
    }

    std::expected<VkDescriptorPool, ngen::Error> DescriptorPools::addPool()
    {
        const std::array<VkDescriptorPoolSize, 3> sizes = {
            VkDescriptorPoolSize{VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, kDescriptorsPerKindPerPool},
            VkDescriptorPoolSize{VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, kDescriptorsPerKindPerPool},
            VkDescriptorPoolSize{VK_DESCRIPTOR_TYPE_SAMPLER, kDescriptorsPerKindPerPool},
        };
        VkDescriptorPoolCreateInfo info{};
        info.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
        // Each bind group frees its own set when it is destroyed.
        info.flags = VK_DESCRIPTOR_POOL_CREATE_FREE_DESCRIPTOR_SET_BIT;
        info.maxSets = kSetsPerPool;
        info.poolSizeCount = static_cast<uint32_t>(sizes.size());
        info.pPoolSizes = sizes.data();

        VkDescriptorPool pool = VK_NULL_HANDLE;
        if (const VkResult result = vkCreateDescriptorPool(device_, &info, nullptr, &pool); result != VK_SUCCESS)
        {
            return std::unexpected(vulkanError("vkCreateDescriptorPool", result));
        }
        pools_.push_back(pool);
        return pool;
    }

    std::expected<DescriptorAllocation, ngen::Error> DescriptorPools::allocate(const VkDescriptorSetLayout layout)
    {
        VkDescriptorSetAllocateInfo info{};
        info.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
        info.descriptorSetCount = 1;
        info.pSetLayouts = &layout;

        // A full or fragmented pool is not an error: the next pool, or a new one, may have room.
        const auto isOutOfRoom = [](const VkResult result) {
            return result == VK_ERROR_OUT_OF_POOL_MEMORY || result == VK_ERROR_FRAGMENTED_POOL;
        };

        VkDescriptorSet set = VK_NULL_HANDLE;
        for (auto pool = pools_.rbegin(); pool != pools_.rend(); ++pool)
        {
            info.descriptorPool = *pool;
            const VkResult result = vkAllocateDescriptorSets(device_, &info, &set);
            if (result == VK_SUCCESS)
            {
                return DescriptorAllocation{*pool, set};
            }
            if (!isOutOfRoom(result))
            {
                return std::unexpected(vulkanError("vkAllocateDescriptorSets", result));
            }
        }

        const auto added = addPool();
        if (!added)
        {
            return std::unexpected(added.error());
        }
        info.descriptorPool = *added;
        if (const VkResult result = vkAllocateDescriptorSets(device_, &info, &set); result != VK_SUCCESS)
        {
            return std::unexpected(vulkanError("vkAllocateDescriptorSets", result));
        }
        return DescriptorAllocation{*added, set};
    }

    std::expected<BindGroup, ngen::Error> BindGroup::create(const VkDevice device, DescriptorPools &pools,
                                                            const VkDescriptorSetLayout setLayout,
                                                            BindGroupDescription description,
                                                            const std::span<const DescriptorWrite> writes)
    {
        const auto allocation = pools.allocate(setLayout);
        if (!allocation)
        {
            return std::unexpected(allocation.error());
        }
        BindGroup group(device, *allocation, std::move(description));

        std::vector<VkWriteDescriptorSet> descriptorWrites;
        descriptorWrites.reserve(writes.size());
        for (const DescriptorWrite &write : writes)
        {
            VkWriteDescriptorSet descriptorWrite{};
            descriptorWrite.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
            descriptorWrite.dstSet = allocation->set;
            descriptorWrite.dstBinding = write.binding;
            descriptorWrite.descriptorCount = 1;
            descriptorWrite.descriptorType = write.type;
            if (write.type == VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER)
            {
                descriptorWrite.pBufferInfo = &write.buffer;
            }
            else
            {
                descriptorWrite.pImageInfo = &write.image;
            }
            descriptorWrites.push_back(descriptorWrite);
        }
        vkUpdateDescriptorSets(device, static_cast<uint32_t>(descriptorWrites.size()), descriptorWrites.data(), 0,
                               nullptr);
        return group;
    }

    BindGroup::BindGroup(const VkDevice device, const DescriptorAllocation allocation, BindGroupDescription description)
        : device_(device), allocation_(allocation), description_(std::move(description))
    {
    }

    BindGroup::BindGroup(BindGroup &&other) noexcept
        : device_(std::exchange(other.device_, VK_NULL_HANDLE)),
          allocation_(std::exchange(other.allocation_, DescriptorAllocation{})),
          description_(std::move(other.description_))
    {
    }

    BindGroup &BindGroup::operator=(BindGroup &&other) noexcept
    {
        if (this != &other)
        {
            release();
            device_ = std::exchange(other.device_, VK_NULL_HANDLE);
            allocation_ = std::exchange(other.allocation_, DescriptorAllocation{});
            description_ = std::move(other.description_);
        }
        return *this;
    }

    BindGroup::~BindGroup()
    {
        release();
    }

    void BindGroup::release()
    {
        if (allocation_.set != VK_NULL_HANDLE)
        {
            (void)vkFreeDescriptorSets(device_, allocation_.pool, 1, &allocation_.set);
            allocation_ = DescriptorAllocation{};
        }
    }
} // namespace ngen::rhi::vulkan
