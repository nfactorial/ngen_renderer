// Spec: build. Behaviour changes go through it.
#include <ngen/platform/sdl_window.h>
#include <ngen/rhi/vulkan/vulkan_device.h>

// Built and never run: it links what a game's start-up does.
int main(int, char *[])
{
    const auto window = ngen::platform::SdlWindow::create({"game", 320, 240});
    const auto device = ngen::rhi::vulkan::VulkanDevice::create({}, {});
    return window.has_value() && device.has_value() ? 0 : 1;
}
