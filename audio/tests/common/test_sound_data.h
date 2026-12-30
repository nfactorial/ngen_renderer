// Test helpers shared by the audio tests. Behaviour changes go through the spec of the thing under test.
#pragma once

#include <ngen/audio/bank.h>

#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace ngen::audio::test
{
    // 0.2 s of a 440 Hz sine, mono: 9 600 frames at 48 kHz once decoded.
    std::span<const std::byte> oggSine();
    // The same sine at 44.1 kHz, mono: about 9 600 frames at 48 kHz once decoded.
    std::span<const std::byte> mp3Sine();

    // A 16-bit PCM WAV of a 440 Hz sine, the same on every channel.
    std::vector<std::byte> makeWav(uint32_t sampleRate, uint16_t channels, uint32_t frames);

    // A 16-bit PCM WAV of `frames` frames of `value`, the same on every channel.
    std::vector<std::byte> makeConstantWav(uint32_t sampleRate, uint16_t channels, uint32_t frames, int16_t value);

    // A ReadCallback over `data`, which the test keeps alive.
    ReadCallback callbackOver(std::span<const std::byte> data);

    // How a callback misbehaves once the decoder has read all of its data, as a looping stream does at
    // its end: its seek fails, or the seek works and every read after it returns 0.
    enum class EndMisbehaviour
    {
        FailSeekAfterEnd,
        ReadNothingAfterRewind,
    };
    // A callback over `data` (a WAV, whose decoder reads exactly its bytes) that misbehaves at its end.
    ReadCallback callbackMisbehavingAtEnd(std::span<const std::byte> data, EndMisbehaviour misbehaviour);
} // namespace ngen::audio::test
