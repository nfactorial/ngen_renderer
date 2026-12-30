// Spec: renderer. Behaviour changes go through it.
#pragma once

#include <ngen/platform/window.h>
#include <ngen/rhi/fake_device.h>

#include <gtest/gtest.h>

#include <cstdint>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace ngen::renderer::tests
{
    // A FakeDevice with a window attached that keeps what it complains of. It checks nothing when a test ends: the
    // fixture that holds it does.
    class CheckedFakeDevice
    {
    public:
        explicit CheckedFakeDevice(const uint32_t sampleCount = 1)
            : device([this, sampleCount] {
                  rhi::DeviceDescription description;
                  description.sampleCount = sampleCount;
                  description.messageSink = [this](const rhi::Severity severity, const std::string_view text) {
                      if (severity != rhi::Severity::Info)
                      {
                          problems.emplace_back(text);
                      }
                  };
                  return rhi::FakeDevice(std::move(description));
              }())
        {
            EXPECT_TRUE(device
                            .attachWindow(platform::NativeWindow{platform::Win32Handles{}},
                                          platform::PixelSize{640, 480})
                            .has_value());
        }

        // The device's sink refers to this object.
        CheckedFakeDevice(const CheckedFakeDevice &) = delete;
        CheckedFakeDevice &operator=(const CheckedFakeDevice &) = delete;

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

        // Declared before the device, so that it outlives the sink that writes to it.
        std::vector<std::string> problems; // the text of each message above Info, in order
        rhi::FakeDevice device;
    };
} // namespace ngen::renderer::tests
