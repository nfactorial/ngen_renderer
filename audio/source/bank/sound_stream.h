// Spec: sound-bank. Behaviour changes go through it.
#pragma once

#include "bank/pcm_source.h"
#include "mixer/stream_buffer.h"
#include "worker/refillable.h"

#include <atomic>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace ngen::audio
{
    // A streamed sound: its decoder and the StreamBuffer the mixer reads. The worker keeps the buffer
    // full through refill(); a looping stream seeks its decoder back to frame 0 at the end and keeps
    // writing, so it never ends, and any other stream marks the buffer ended at its end. A stream that
    // stops early (a read error, a failed rewind, or nothing read after one) also marks the buffer
    // ended, and records why for the game thread to take.
    class SoundStream final : public Refillable
    {
    public:
        SoundStream(std::unique_ptr<PcmSource> decoder, uint32_t bufferFrames, bool looping);

        void refill() override;

        [[nodiscard]] StreamBuffer &buffer()
        {
            return buffer_;
        }

        // Game thread. Why the stream ended early, the first time it is asked after that; nothing before
        // and nothing after. Reading `failed_` with acquire makes the worker's write of the reason visible.
        [[nodiscard]] std::optional<std::string> takeFailure();

    private:
        // Worker thread. Records why the stream is ending, then ends it.
        void fail(std::string reason);

        std::unique_ptr<PcmSource> decoder_;
        StreamBuffer buffer_;
        bool looping_;
        std::vector<float> scratch_; // one read's frames, so a refill allocates nothing
        // Written once by the worker before the release store of `failed_`; read by the game thread
        // only after an acquire load of it.
        std::string failure_;
        std::atomic<bool> failed_{false};
        bool reported_ = false; // game thread only
    };
} // namespace ngen::audio
