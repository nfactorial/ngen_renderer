// Spec: material-reload. Behaviour changes go through it.
#include "reloading.h"

#include <ngen/rhi/fake_device.h>

#include <cstdio>

int main()
{
    ngen::rhi::FakeDevice device;
    const auto renderer = ngen::renderer::Renderer::create(device, {});
    if (!renderer)
    {
        std::puts(renderer.error().message.c_str());
        return 1;
    }
    std::puts(startReloading(**renderer).c_str());
    return 0;
}
