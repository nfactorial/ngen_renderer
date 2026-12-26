// Spec: material-store. Behaviour changes go through it.
#pragma once

#include "error_mentions.h"
#include "forwarding_device.h"

#include <ngen/renderer/material.h>
#include <ngen/renderer/renderer.h>
#include <ngen/rhi/fake_device.h>

#include <gtest/gtest.h>

#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

// The fixture and helpers MaterialStore's FakeDevice tests share. A helper used by one area stays in that area's file.
namespace ngen::renderer::tests
{
    using namespace ngen::rhi;
    using ngen::platform::NativeWindow;
    using ngen::platform::PixelSize;
    using ngen::platform::Win32Handles;

    inline const std::array<std::byte, 4> kSpirv{};

    // Distinct from the frame layout, so a pipeline that swapped the two would show it.
    inline const BindGroupLayout kPassLayout{{{0, BindingKind::UniformBuffer}, {1, BindingKind::UniformBuffer}}};

    // `count` bytes holding 0, 1, 2, ...
    inline std::vector<std::byte> counting(const size_t count)
    {
        std::vector<std::byte> bytes(count);
        for (size_t i = 0; i < count; ++i)
        {
            bytes[i] = static_cast<std::byte>(i);
        }
        return bytes;
    }

    // A texture and its sampler, as the two resource fields they are.
    inline std::vector<MaterialResource> pair(const TextureHandle texture, const SamplerHandle sampler)
    {
        return {{{texture}}, {{sampler}}};
    }

    // What the device holds, freed or not.
    struct LiveCounts
    {
        size_t shaders;
        size_t pipelines;
        size_t buffers;
        size_t groups;

        friend bool operator==(const LiveCounts &, const LiveCounts &) = default;
    };

    // The forward shader's fragment constants: alphaTest, alphaCutoff and alphaFades, at ids 0, 1 and 2.
    inline std::vector<ShaderConstant> forwardConstants(const uint32_t alphaTest, const float cutoff,
                                                        const uint32_t fades)
    {
        return {{0, alphaTest}, {1, std::bit_cast<uint32_t>(cutoff)}, {2, fades}};
    }

    // The buffer range a group's entry 0, the parameter block, names; a null range when it names none.
    inline BufferRange parameterRange(const BindGroupDescription &group)
    {
        if (group.entries.empty() || group.entries[0].binding != 0 ||
            !std::holds_alternative<BufferRange>(group.entries[0].resource))
        {
            ADD_FAILURE() << "entry 0 of the group is not a buffer range";
            return {};
        }
        return std::get<BufferRange>(group.entries[0].resource);
    }

    class MaterialStoreTest : public ::testing::Test
    {
    protected:
        explicit MaterialStoreTest(const uint32_t sampleCount = 1)
            : device([this, sampleCount] {
                  DeviceDescription description;
                  description.sampleCount = sampleCount;
                  description.messageSink = [this](const Severity severity, const std::string_view text) {
                      if (severity != Severity::Info)
                      {
                          problems.emplace_back(text);
                      }
                  };
                  return FakeDevice(std::move(description));
              }()),
              forwarding(device)
        {
            EXPECT_TRUE(device.attachWindow(NativeWindow{Win32Handles{}}, PixelSize{640, 480}).has_value());
        }

        // Nothing the store does should make the device report a warning or error.
        void TearDown() override
        {
            EXPECT_TRUE(problems.empty()) << (problems.empty() ? "" : problems.front());
        }

        LiveCounts live() const
        {
            return {device.liveShaders(), device.livePipelines(), device.liveBuffers(), device.liveBindGroups()};
        }

        // Ends a frame so resources destroyed now wait for it, as they would on a GPU.
        void runFrame()
        {
            ASSERT_TRUE(device.beginFrame().has_value());
            ASSERT_TRUE(device.endFrame().has_value());
        }

        // Finishes every frame, then begins and ends one, which frees what the finished frames were keeping.
        void finishFrames()
        {
            device.completeFrames();
            runFrame();
        }

        MaterialStore makeStore()
        {
            return MaterialStore(forwarding, Renderer::frameGroupLayout(), kPassLayout);
        }

        static MaterialDescription plain()
        {
            MaterialDescription description;
            description.spirv = kSpirv;
            return description;
        }

        std::vector<std::string> problems;
        FakeDevice device;
        ForwardingDevice forwarding;
    };
} // namespace ngen::renderer::tests
