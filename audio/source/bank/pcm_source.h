// Spec: sound-bank. Behaviour changes go through it.
#pragma once

#include <ngen/error.h>

#include <cstdint>
#include <expected>
#include <span>

namespace ngen::audio
{
    // Where a stream reads its decoded frames from: the SoundDecoder in the library, and a double that
    // fails on demand in tests, since a miniaudio decoder rarely reports a read error.
    class PcmSource
    {
    public:
        PcmSource() = default;
        virtual ~PcmSource() = default;
        PcmSource(const PcmSource &) = delete;
        PcmSource &operator=(const PcmSource &) = delete;

        [[nodiscard]] virtual uint32_t channels() const = 0;
        // Reads up to samples.size() / channels() whole frames and returns how many; 0 at the end.
        [[nodiscard]] virtual std::expected<uint32_t, ngen::Error> read(std::span<float> samples) = 0;
        // Back to frame 0.
        [[nodiscard]] virtual std::expected<void, ngen::Error> seekToStart() = 0;
    };
} // namespace ngen::audio
