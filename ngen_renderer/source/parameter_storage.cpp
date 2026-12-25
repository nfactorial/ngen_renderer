// Spec: material-store. Behaviour changes go through it.
#include "parameter_storage.h"

#include <algorithm>
#include <utility>

namespace ngen::renderer
{
    ParameterStorage::ParameterStorage(rhi::Device &device) : device_(device), buffers_(device)
    {
    }

    std::expected<rhi::BufferRange, ngen::Error> ParameterStorage::store(const std::span<const std::byte> bytes)
    {
        const uint64_t alignment = device_.bufferOffsetAlignment();
        const uint64_t size = (bytes.size() + alignment - 1) / alignment * alignment;
        const uint64_t finished = device_.framesFinished();

        for (Page &page : pages_)
        {
            std::erase_if(page.places, [finished](const Place &place) {
                return place.releasedAt.has_value() && *place.releasedAt <= finished;
            });

            uint64_t offset = 0;
            auto next = page.places.cbegin();
            while (next != page.places.cend() && next->offset - offset < size)
            {
                offset = next->offset + next->size;
                ++next;
            }
            if (offset + size <= kParameterPageBytes)
            {
                return write(page, next, offset, size, bytes);
            }
        }

        buffers_.reserve({.buffers = 1});
        auto buffer = device_.createBuffer(rhi::BufferDescription{kParameterPageBytes, rhi::BufferUsage::Uniform});
        if (!buffer)
        {
            return std::unexpected(std::move(buffer.error()));
        }
        buffers_.add(*buffer);
        Page &page = pages_.emplace_back(Page{*buffer, {}});
        return write(page, page.places.cend(), 0, size, bytes);
    }

    void ParameterStorage::release(const rhi::BufferRange range)
    {
        // Only marks the place, so it allocates nothing and is safe to call from a destructor.
        Page &page = *std::ranges::find(pages_, range.buffer, &Page::buffer);
        std::ranges::find(page.places, range.offset, &Place::offset)->releasedAt = device_.framesBegun();
    }

    std::expected<rhi::BufferRange, ngen::Error> ParameterStorage::write(Page &page,
                                                                         const std::vector<Place>::const_iterator next,
                                                                         const uint64_t offset, const uint64_t size,
                                                                         const std::span<const std::byte> bytes)
    {
        if (auto written = device_.writeBuffer(page.buffer, offset, bytes); !written)
        {
            return std::unexpected(std::move(written.error()));
        }
        page.places.insert(next, Place{offset, size, std::nullopt});
        return rhi::BufferRange{page.buffer, offset, bytes.size()};
    }
} // namespace ngen::renderer
