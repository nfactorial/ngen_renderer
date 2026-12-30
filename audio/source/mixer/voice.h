// Spec: audio-mixer. Behaviour changes go through it.
#pragma once

#include "mixer/gain_ramp.h"
#include "mixer/stream_buffer.h"

#include <ngen/audio/types.h>
#include <ngen/handle.h>

#include <array>
#include <cstdint>
#include <variant>

namespace ngen::audio
{
    // A sound held whole in memory: frameCount frames of `channels` interleaved floats at 48 kHz.
    struct ResidentSound
    {
        const float *frames = nullptr;
        uint32_t channels = 1;
        uint64_t frameCount = 0;
    };

    // Where a voice reads its frames. The mixer never owns the memory either one points to.
    using SoundSource = std::variant<ResidentSound, StreamBuffer *>;

    // The gains a voice's pan gives its source's left and right output.
    struct PanGains
    {
        float left = 1.0F;
        float right = 1.0F;
    };

    // The stream frames a streamed voice interpolates between: `count` frames (0 to 2) from frame
    // `first` of the stream, each stored as 2 floats whatever the channel count.
    struct StreamWindow
    {
        std::array<float, 4> samples{};
        uint64_t first = 0;
        uint32_t count = 0;
    };

    // What spatialising a voice needs of the listener: its position and unit right axis.
    struct ListenerFrame
    {
        Vec3 position;
        Vec3 right{1.0F, 0.0F, 0.0F};
    };

    // A spatial voice's position and what the listener makes of it. The distance gain and pan are
    // computed once per block, and each moves linearly across the block from `previous*` to the
    // current value.
    struct SpatialState
    {
        bool enabled = false;
        Vec3 position;
        float minDistance = 1.0F;
        float maxDistance = 50.0F;
        float distanceGain = 1.0F;
        float pan = 0.0F;
        float previousDistanceGain = 1.0F;
        float previousPan = 0.0F;
        bool firstBlock = true; // the voice has not yet had a block computed: it starts at its computed values
    };

    // One of the mixer's voice slots; free while `voice` is null.
    struct VoiceSlot
    {
        Handle<Voice> voice;
        SoundSource source;
        uint32_t channels = 1;
        uint32_t bus = 0;
        uint64_t soundId = 0;
        uint64_t bankId = 0;
        GainRamp gain{0.0F};
        float pitch = 1.0F;
        PanGains pan; // from the voice's own pan; a spatial voice uses `spatial.pan` instead
        SpatialState spatial;
        bool looping = false;
        int32_t priority = 0;
        uint64_t startOrder = 0; // lower started earlier
        double position = 0.0;   // in source frames
        StreamWindow window;
        bool stopping = false;    // ramping to silence, then ends Stopped
        bool underrunning = false; // the last block it rendered underran
    };
} // namespace ngen::audio
