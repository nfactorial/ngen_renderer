// Spec: rhi-vulkan. Behaviour changes go through it.
#pragma once

#include <ngen/error.h>
#include <ngen/rhi/descriptions.h>

#include <vulkan/vulkan.h>

#include <cstdint>
#include <expected>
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

    // The descriptor type a binding of the kind has.
    [[nodiscard]] VkDescriptorType toDescriptorType(BindingKind kind);

    // A VkBufferView, through which a texel buffer is read. Move-only; destroying it destroys the view.
    class BufferView
    {
    public:
        // No view.
        BufferView() = default;

        // A view of the range of the buffer as texels of the format. The range has already been checked.
        [[nodiscard]] static std::expected<BufferView, ngen::Error> create(VkDevice device, VkBuffer buffer,
                                                                           TexelFormat format, uint64_t offset,
                                                                           uint64_t size);

        BufferView(BufferView &&other) noexcept;
        BufferView &operator=(BufferView &&other) noexcept;
        BufferView(const BufferView &) = delete;
        BufferView &operator=(const BufferView &) = delete;
        ~BufferView();

        // VK_NULL_HANDLE when there is no view. A reference, for a descriptor write to point at.
        [[nodiscard]] const VkBufferView &handle() const
        {
            return view_;
        }

    private:
        BufferView(VkDevice device, VkBufferView view);
        void release();

        VkDevice device_ = VK_NULL_HANDLE;
        VkBufferView view_ = VK_NULL_HANDLE;
    };

    // One element of a binding, resolved to what its descriptor names: `buffer` for a UNIFORM_BUFFER or
    // STORAGE_BUFFER descriptor, `view` for UNIFORM_TEXEL_BUFFER, `image` for SAMPLED_IMAGE and SAMPLER.
    struct DescriptorWrite
    {
        uint32_t binding = 0;
        uint32_t element = 0;
        VkDescriptorType type = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
        VkDescriptorBufferInfo buffer{};
        VkDescriptorImageInfo image{};
        BufferView view;
    };

    // A bind group handle's resource: a descriptor set written once with its resources, the buffer views of its texel
    // buffers, and the description it was made from, whose handles the command list checks are still live when the
    // group is bound. Move-only; destroying it frees the set to its pool and destroys the views.
    class BindGroup
    {
    public:
        // Allocates a set of the layout and writes one descriptor per entry of writes, keeping their buffer views.
        // The description has already been validated, and writes resolved from its entries.
        [[nodiscard]] static std::expected<BindGroup, ngen::Error> create(VkDevice device, DescriptorPools &pools,
                                                                          VkDescriptorSetLayout setLayout,
                                                                          BindGroupDescription description,
                                                                          std::vector<DescriptorWrite> writes);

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
        std::vector<BufferView> views_;
    };
} // namespace ngen::rhi::vulkan
