// Spec: audio-mixer. Behaviour changes go through it.
#pragma once

#include <atomic>
#include <cstdint>
#include <span>
#include <vector>

namespace ngen::audio
{
    // A fixed-capacity lock-free ring of interleaved 48 kHz float frames, written by one thread and
    // read by another, with an end-of-stream mark. A buffer serves one stream: it can't be reset.
    //
    // The caller guarantees channels is 1 or 2, capacityFrames is above 0, and every span holds a
    // whole number of frames.
    class StreamBuffer
    {
    public:
        StreamBuffer(uint32_t channels, uint32_t capacityFrames);

        // Writer thread: how many frames write would accept now.
        [[nodiscard]] uint32_t writableFrames() const;
        // Writer thread: writes as many whole frames as fit, and returns how many. After markEnded it
        // writes nothing and returns 0.
        uint32_t write(std::span<const float> samples);
        // Writer thread: no frame follows those already written. Marking it again does nothing.
        void markEnded();

        // Reader thread: reads up to samples.size() / channels frames, and returns how many.
        uint32_t read(std::span<float> samples);
        // Reader thread: the buffer is marked ended and every frame has been read.
        [[nodiscard]] bool ended() const;

        [[nodiscard]] uint32_t channels() const;
        [[nodiscard]] uint32_t capacityFrames() const;

    private:
        static_assert(std::atomic<uint32_t>::is_always_lock_free);

        [[nodiscard]] uint32_t usedFrames(uint32_t readFrame, uint32_t writeFrame) const;

        uint32_t channels_;
        uint32_t capacityFrames_;
        // capacityFrames + 1 frames: one stays empty, so a full ring and an empty one differ.
        std::vector<float> samples_;
        std::atomic<uint32_t> readFrame_{0};  // written only by the reader
        std::atomic<uint32_t> writeFrame_{0}; // written only by the writer
        std::atomic<bool> ended_{false};      // written only by the writer
    };
} // namespace ngen::audio
