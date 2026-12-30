// Spec: sound-bank. Behaviour changes go through it.
#pragma once

#include "bank/pcm_source.h"

#include <ngen/audio/bank.h>
#include <ngen/error.h>

#include <cstdint>
#include <expected>
#include <memory>
#include <span>

namespace ngen::audio
{
    // Decodes one encoded sound to interleaved 48 kHz float with 1 or 2 channels: a source with more
    // channels is downmixed to stereo. Wraps miniaudio's ma_decoder, which stays out of this header.
    class SoundDecoder final : public PcmSource
    {
    public:
        // Fails when the data isn't the given format or the decoder can't be set up; the error names
        // the miniaudio call and its result. A memory source must stay valid for the decoder's life.
        [[nodiscard]] static std::expected<std::unique_ptr<SoundDecoder>, Error> create(const SoundData &source,
                                                                                        SoundFormat format);

        ~SoundDecoder() override;

        [[nodiscard]] uint32_t channels() const override;
        // The sound's length in frames, or 0 when the format can't tell without decoding it (Ogg Vorbis).
        [[nodiscard]] uint64_t lengthFrames() const;

        [[nodiscard]] std::expected<uint32_t, Error> read(std::span<float> samples) override;
        [[nodiscard]] std::expected<void, Error> seekToStart() override;

    private:
        struct Impl;
        explicit SoundDecoder(std::unique_ptr<Impl> impl);

        std::unique_ptr<Impl> impl_;
    };
} // namespace ngen::audio
