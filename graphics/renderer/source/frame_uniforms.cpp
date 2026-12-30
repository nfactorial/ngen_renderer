// Spec: renderer. Behaviour changes go through it.
#include "frame_uniforms.h"

#include "frame_group.h"

#include <ngen/renderer/lighting.h>

#include <utility>

namespace ngen::renderer
{
    namespace
    {
        constexpr uint64_t kRotationBytes = sizeof(std::array<float, 4>);
        constexpr uint64_t kCameraBytes = sizeof(std::array<float, 36>);

        uint64_t alignedUp(const uint64_t size, const uint64_t alignment)
        {
            return (size + alignment - 1) / alignment * alignment;
        }
    } // namespace

    FrameUniforms::FrameUniforms(rhi::Device &device, const uint32_t renderLists, const PlaceLayout &layout)
        : device_(&device), resources_(device), renderLists_(renderLists), layout_(layout)
    {
    }

    std::expected<FrameUniforms, ngen::Error> FrameUniforms::create(rhi::Device &device, const uint32_t renderLists,
                                                                    const size_t stageCount)
    {
        const uint64_t alignment = device.bufferOffsetAlignment();
        PlaceLayout layout{};
        layout.lightPool = alignedUp(kRotationBytes, alignment);
        layout.cameras = layout.lightPool + alignedUp(kLightPoolBytes, alignment);
        layout.cameraStride = alignedUp(kCameraBytes, alignment);
        layout.size = layout.cameras + layout.cameraStride * stageCount;
        const uint64_t placeCount = uint64_t{rhi::kMaxFramesInFlight} * renderLists;

        // Owns what is created, so an early return destroys it. Room for every handle is reserved before the first is
        // created, so recording one cannot fail and leak it.
        FrameUniforms uniforms(device, renderLists, layout);
        uniforms.resources_.reserve({.buffers = 1, .groups = static_cast<size_t>(placeCount * (1 + stageCount))});
        uniforms.places_.reserve(static_cast<size_t>(placeCount));

        auto buffer = device.createBuffer(rhi::BufferDescription{placeCount * layout.size, rhi::BufferUsage::Uniform});
        if (!buffer)
        {
            return std::unexpected(std::move(buffer.error()));
        }
        uniforms.resources_.add(*buffer);
        uniforms.buffer_ = *buffer;

        for (uint64_t i = 0; i < placeCount; ++i)
        {
            Place place{i * layout.size, {}, {}};
            auto frameGroup = device.createBindGroup(
                {frameGroupLayout(),
                 {{0, rhi::BufferRange{*buffer, place.offset, kRotationBytes}},
                  {1, rhi::BufferRange{*buffer, place.offset + layout.lightPool, kLightPoolBytes}}}});
            if (!frameGroup)
            {
                return std::unexpected(std::move(frameGroup.error()));
            }
            uniforms.resources_.add(*frameGroup);
            place.frameGroup = *frameGroup;

            for (size_t stage = 0; stage < stageCount; ++stage)
            {
                const uint64_t offset = place.offset + layout.cameras + layout.cameraStride * stage;
                auto cameraGroup = device.createBindGroup(
                    {passGroupLayout(), {{0, rhi::BufferRange{*buffer, offset, kCameraBytes}}}});
                if (!cameraGroup)
                {
                    return std::unexpected(std::move(cameraGroup.error()));
                }
                uniforms.resources_.add(*cameraGroup);
                place.cameraGroups.push_back(*cameraGroup);
            }
            uniforms.places_.push_back(std::move(place));
        }
        return uniforms;
    }

    std::expected<rhi::BindGroupHandle, ngen::Error> FrameUniforms::writeFrame(
        const size_t list, const std::array<float, 4> &rotation,
        const std::span<const std::byte, kLightPoolBytes> lightPool)
    {
        const Place &place = placeOf(list);
        if (auto written = device_->writeBuffer(buffer_, place.offset, std::as_bytes(std::span(rotation))); !written)
        {
            return std::unexpected(std::move(written.error()));
        }
        if (auto written = device_->writeBuffer(buffer_, place.offset + layout_.lightPool, lightPool); !written)
        {
            return std::unexpected(std::move(written.error()));
        }
        return place.frameGroup;
    }

    std::expected<rhi::BindGroupHandle, ngen::Error> FrameUniforms::writeCamera(const size_t list, const size_t stage,
                                                                                const std::array<float, 36> &block)
    {
        const Place &place = placeOf(list);
        const uint64_t offset = place.offset + layout_.cameras + layout_.cameraStride * stage;
        if (auto written = device_->writeBuffer(buffer_, offset, std::as_bytes(std::span(block))); !written)
        {
            return std::unexpected(std::move(written.error()));
        }
        return place.cameraGroups[stage];
    }

    const FrameUniforms::Place &FrameUniforms::placeOf(const size_t list) const
    {
        // The device's own count, because the game may begin frames on it that the renderer does not see.
        const uint64_t region = device_->framesBegun() % rhi::kMaxFramesInFlight;
        return places_[static_cast<size_t>(region * renderLists_ + list)];
    }
} // namespace ngen::renderer
