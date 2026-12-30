// Spec: sound-bank. Behaviour changes go through it.
#include "bank/sound_stream.h"

#include <algorithm>
#include <string>
#include <utility>

namespace ngen::audio
{
    namespace
    {
        constexpr uint32_t kReadChunkFrames = 4096;
    } // namespace

    SoundStream::SoundStream(std::unique_ptr<PcmSource> decoder, const uint32_t bufferFrames, const bool looping)
        : decoder_(std::move(decoder)), buffer_(decoder_->channels(), bufferFrames), looping_(looping),
          scratch_(static_cast<size_t>(kReadChunkFrames) * decoder_->channels())
    {
    }

    std::optional<std::string> SoundStream::takeFailure()
    {
        if (reported_ || !failed_.load(std::memory_order_acquire))
        {
            return std::nullopt;
        }
        reported_ = true;
        return failure_;
    }

    void SoundStream::fail(std::string reason)
    {
        failure_ = std::move(reason);
        failed_.store(true, std::memory_order_release);
        buffer_.markEnded();
    }

    void SoundStream::refill()
    {
        // A failed stream is ended and its record is the game thread's to read: nothing more to write.
        if (failed_.load(std::memory_order_relaxed))
        {
            return;
        }
        const uint32_t channels = buffer_.channels();
        // A looping sound that yields nothing straight after a seek to 0 has nothing to loop.
        bool justRewound = false;

        for (uint32_t writable = buffer_.writableFrames(); writable > 0; writable = buffer_.writableFrames())
        {
            const uint32_t wanted = std::min(writable, kReadChunkFrames);
            const auto read = decoder_->read(std::span<float>(scratch_.data(), static_cast<size_t>(wanted) * channels));
            if (!read)
            {
                fail(read.error().message);
                return;
            }
            if (*read == 0)
            {
                if (!looping_)
                {
                    buffer_.markEnded();
                    return;
                }
                if (justRewound)
                {
                    fail("the looping stream read nothing after rewinding to the start");
                    return;
                }
                if (const auto rewound = decoder_->seekToStart(); !rewound)
                {
                    fail("rewinding to the start failed: " + rewound.error().message);
                    return;
                }
                justRewound = true;
                continue;
            }
            justRewound = false;
            (void)buffer_.write(std::span<const float>(scratch_.data(), static_cast<size_t>(*read) * channels));
        }
    }
} // namespace ngen::audio
