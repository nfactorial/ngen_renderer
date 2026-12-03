// Spec: rhi-vulkan. Behaviour changes go through it.
#pragma once

#include <ngen/error.h>
#include <ngen/rhi/descriptions.h>

#include <vulkan/vulkan.h>

#include <cstdint>
#include <expected>
#include <span>
#include <vector>

namespace ngen::rhi::vulkan
{
    // Every bind group binding, and the push constants, are visible to both stages.
    constexpr VkShaderStageFlags kBindingStages = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT;

    // One VkDescriptorSetLayout per distinct BindGroupLayout, created on first use and kept until the cache is
    // destroyed. An empty layout is a set layout with no bindings, so a pipeline layout always has all three sets.
    class SetLayoutCache
    {
    public:
        explicit SetLayoutCache(VkDevice device);
        ~SetLayoutCache();
        SetLayoutCache(const SetLayoutCache &) = delete;
        SetLayoutCache &operator=(const SetLayoutCache &) = delete;

        // The layout has already been validated.
        [[nodiscard]] std::expected<VkDescriptorSetLayout, ngen::Error> get(const BindGroupLayout &layout);

    private:
        struct Entry
        {
            BindGroupLayout layout;
            VkDescriptorSetLayout setLayout;
        };

        VkDevice device_;
        std::vector<Entry> entries_;
    };

    // A descriptor set and the pool it was allocated from, which it is freed to.
    struct DescriptorAllocation
    {
        VkDescriptorPool pool = VK_NULL_HANDLE;
        VkDescriptorSet set = VK_NULL_HANDLE;
    };

    // The descriptor pools bind groups' sets come from, each created with FREE_DESCRIPTOR_SET_BIT and holding 256
    // sets and 256 descriptors of each kind. A pool is added when none has room. Destroying them frees every set
    // still allocated, so the bind groups go first.
    class DescriptorPools
    {
    public:
        explicit DescriptorPools(VkDevice device);
        ~DescriptorPools();
        DescriptorPools(const DescriptorPools &) = delete;
        DescriptorPools &operator=(const DescriptorPools &) = delete;

        // Tries each pool, newest first; when every one is out of pool memory or fragmented, adds a pool and tries
        // once more.
        [[nodiscard]] std::expected<DescriptorAllocation, ngen::Error> allocate(VkDescriptorSetLayout layout);

    private:
        [[nodiscard]] std::expected<VkDescriptorPool, ngen::Error> addPool();

        VkDevice device_;
        std::vector<VkDescriptorPool> pools_;
    };

    // One binding's resource, resolved to what its descriptor names: `buffer` for a UNIFORM_BUFFER descriptor,
    // `image` for SAMPLED_IMAGE and SAMPLER.
    struct DescriptorWrite
    {
        uint32_t binding = 0;
        VkDescriptorType type = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
        VkDescriptorBufferInfo buffer{};
        VkDescriptorImageInfo image{};
    };

    // A bind group handle's resource: a descriptor set written once with its resources, and the description it was
    // made from, whose handles the command list checks are still live when the group is bound. Move-only;
    // destroying it frees the set to its pool.
    class BindGroup
    {
    public:
        // Allocates a set of the layout and writes one descriptor per entry of writes. The description has already
        // been validated, and writes resolved from its entries.
        [[nodiscard]] static std::expected<BindGroup, ngen::Error> create(VkDevice device, DescriptorPools &pools,
                                                                          VkDescriptorSetLayout setLayout,
                                                                          BindGroupDescription description,
                                                                          std::span<const DescriptorWrite> writes);

        BindGroup(BindGroup &&other) noexcept;
        BindGroup &operator=(BindGroup &&other) noexcept;
        BindGroup(const BindGroup &) = delete;
        BindGroup &operator=(const BindGroup &) = delete;
        ~BindGroup();

        [[nodiscard]] VkDescriptorSet set() const
        {
            return allocation_.set;
        }

        [[nodiscard]] const BindGroupDescription &description() const
        {
            return description_;
        }

    private:
        BindGroup(VkDevice device, DescriptorAllocation allocation, BindGroupDescription description);
        void release();

        VkDevice device_ = VK_NULL_HANDLE;
        DescriptorAllocation allocation_;
        BindGroupDescription description_;
    };
} // namespace ngen::rhi::vulkan
