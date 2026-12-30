// Spec: build. Behaviour changes go through it.
#include <ngen/audio/audio_device.h>

// Built and never run: it links what a game's start-up does.
int main()
{
    const auto device = ngen::audio::AudioDevice::create({.buses = {"SFX"}});
    return device.has_value() ? 0 : 1;
}
