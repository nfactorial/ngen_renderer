// Spec: sound-bank. Behaviour changes go through it.
#pragma once

#include <ngen/audio/types.h>
#include <ngen/handle.h>

#include <cstddef>
#include <cstdint>
#include <functional>
#include <span>
#include <variant>
#include <vector>

namespace ngen::audio
{
    // Tags for Handle<Bank> and Handle<Sound>.
    struct Bank;
    struct Sound;

    // Reads and seeks a sound's encoded bytes. `read` fills the span as far as it can and returns the
    // bytes written, 0 at the end; `seek` moves to an absolute offset and returns whether it did.
    struct ReadCallback
    {
        std::function<size_t(std::span<std::byte>)> read;
        std::function<bool(uint64_t offset)> seek;
    };

    // Encoded bytes, in memory or behind callbacks.
    using SoundData = std::variant<std::span<const std::byte>, ReadCallback>;

    enum class SoundFormat
    {
        Wav,
        OggVorbis,
        Mp3,
    };

    // An index into the mixer's buses.
    struct BusId
    {
        uint32_t index = 0;
    };

    enum class BankState
    {
        Loading,
        Ready,
    };

    // One sound of a bank and how it plays. A resident sound's memory source must stay valid until its
    // bank is ready or failed, a streamed sound's until its bank is unloaded.
    struct BankEntry
    {
        SoundData source;
        SoundFormat format = SoundFormat::Wav;
        bool streamed = false;
        BusId bus;
        float volume = 1.0F;
        uint32_t maxConcurrent = 0; // 0 means no limit; a streamed sound plays one voice whatever this says
        LimitPolicy onLimit = LimitPolicy::StopOldest;
        int32_t priority = 0;
        bool looping = false;
    };

    // What a bank's load returns: the bank and one sound per entry, in entry order.
    struct BankLoad
    {
        Handle<Bank> bank;
        std::vector<Handle<Sound>> sounds;
    };
} // namespace ngen::audio
