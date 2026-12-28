// Spec: renderer. Behaviour changes go through it.
#pragma once

#include "device_resources.h"

#include <ngen/error.h>
#include <ngen/renderer/lighting.h>
#include <ngen/rhi/device.h>
#include <ngen/rhi/handle.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <span>
#include <vector>

namespace ngen::renderer
{
    // The uniform blocks of every render list a frame may draw, and the Frame and Pass groups over them, made once and
    // rewritten each frame. They are in one buffer, with a region for each frame that may be in flight and in it a place
    // for each render list: its rotation, its light pool and a camera for each stage.
    //
    // The writes are made between a beginFrame that returned a command list and its endFrame. They go to the region the
    // device's framesBegun() picks: the last frame that used it is kMaxFramesInFlight frames back, which the device has
    // finished by then, so nothing the GPU may still be reading is overwritten.
    class FrameUniforms
    {
    public:
        // Room for `renderLists` lists, at least 1, of at most `stageCount` stages. `device` is not owned and must
        // outlive the uniforms. A failure leaves nothing it created live.
        [[nodiscard]] static std::expected<FrameUniforms, ngen::Error> create(rhi::Device &device, uint32_t renderLists,
                                                                              size_t stageCount);

        // Writes the blocks of the frame's list of that index, in the order drawn, and returns the group of
        // frameGroupLayout() over them.
        [[nodiscard]] std::expected<rhi::BindGroupHandle, ngen::Error> writeFrame(
            size_t list, const std::array<float, 4> &rotation, std::span<const std::byte, kLightPoolBytes> lightPool);

        // Writes the camera block of that list's stage and returns the group of passGroupLayout() over it.
        [[nodiscard]] std::expected<rhi::BindGroupHandle, ngen::Error> writeCamera(
            size_t list, size_t stage, const std::array<float, 36> &block);

    private:
        // Where the blocks are in a place, from its start; the rotation is at 0. Each is a multiple of the device's
        // bufferOffsetAlignment().
        struct PlaceLayout
        {
            uint64_t lightPool;
            uint64_t cameras; // the first stage's; each other one is cameraStride after the one before it
            uint64_t cameraStride;
            uint64_t size;
        };

        // One render list's place in one region.
        struct Place
        {
            uint64_t offset;
            rhi::BindGroupHandle frameGroup;
            std::vector<rhi::BindGroupHandle> cameraGroups; // one per stage
        };

        FrameUniforms(rhi::Device &device, uint32_t renderLists, const PlaceLayout &layout);

        // The list's place in the region of the frame being recorded.
        [[nodiscard]] const Place &placeOf(size_t list) const;

        rhi::Device *device_;
        DeviceResources resources_; // owns the buffer and the groups
        rhi::BufferHandle buffer_;
        uint32_t renderLists_;
        PlaceLayout layout_;
        std::vector<Place> places_; // region by region, each holding renderLists_ places
    };
} // namespace ngen::renderer
