// Spec: material-store. Behaviour changes go through it.
#pragma once

#include "device_resources.h"

#include <ngen/error.h>
#include <ngen/rhi/descriptions.h>
#include <ngen/rhi/device.h>

#include <cstddef>
#include <cstdint>
#include <expected>
#include <optional>
#include <span>
#include <vector>

namespace ngen::renderer
{
    // The largest parameter block: the uniform buffer range every Vulkan device supports.
    constexpr size_t kMaxParameterBytes = 16384;

    // The size of each uniform buffer that blocks are kept in.
    constexpr uint64_t kParameterPageBytes = 65536;

    // Owns the uniform buffers that blocks of parameters are kept in ("pages"), and decides where in them each block
    // goes. A page lives until the storage is destroyed. A block's place takes its size rounded up to the device's
    // bufferOffsetAlignment().
    class ParameterStorage
    {
    public:
        // `device` is not owned and must outlive the storage. Nothing is created until the first store.
        explicit ParameterStorage(rhi::Device &device);

        // Takes the first free place that fits, from the oldest page's start on (creating a page when none has room),
        // writes `bytes` there and returns it, its size that of the bytes. `bytes` is 1 to kMaxParameterBytes long.
        // When creating a page or writing fails, the device's error is returned and the place stays free.
        [[nodiscard]] std::expected<rhi::BufferRange, ngen::Error> store(std::span<const std::byte> bytes);

        // Gives back a place store returned. It is free again once every frame begun before this call has finished,
        // because such a frame may still read it.
        void release(rhi::BufferRange range);

    private:
        // A stretch of a page that is not free.
        struct Place
        {
            uint64_t offset;
            uint64_t size; // rounded up to the alignment
            // The device's framesBegun() when the place was released; empty while it is in use.
            std::optional<uint64_t> releasedAt;
        };

        struct Page
        {
            rhi::BufferHandle buffer;
            // In offset order; the gaps between them are the free space, so free neighbours are always joined.
            std::vector<Place> places;
        };

        // Writes `bytes` at `offset` of the page and records the place before `next`.
        [[nodiscard]] std::expected<rhi::BufferRange, ngen::Error> write(Page &page,
                                                                         std::vector<Place>::const_iterator next,
                                                                         uint64_t offset, uint64_t size,
                                                                         std::span<const std::byte> bytes);

        rhi::Device &device_;
        DeviceResources buffers_;
        std::vector<Page> pages_;
    };
} // namespace ngen::renderer
