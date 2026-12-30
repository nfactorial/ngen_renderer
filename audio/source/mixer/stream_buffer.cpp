// Spec: audio-mixer. Behaviour changes go through it.
#include "mixer/stream_buffer.h"

#include <algorithm>

namespace ngen::audio
{
    StreamBuffer::StreamBuffer(const uint32_t channels, const uint32_t capacityFrames)
        : channels_(channels), capacityFrames_(capacityFrames),
          samples_(static_cast<size_t>(capacityFrames + 1) * channels)
    {
    }

    uint32_t StreamBuffer::writableFrames() const
    {
        // Acquire on the reader's index: the frames it has read are no longer read once it moves past
        // them, so they may be overwritten.
        return capacityFrames_ - usedFrames(readFrame_.load(std::memory_order_acquire),
                                            writeFrame_.load(std::memory_order_relaxed));
    }

    uint32_t StreamBuffer::write(const std::span<const float> samples)
    {
        if (ended_.load(std::memory_order_relaxed))
        {
            return 0;
        }

        const auto frames =
            static_cast<uint32_t>(std::min<size_t>(samples.size() / channels_, writableFrames()));
        const uint32_t slots = capacityFrames_ + 1;
        const uint32_t start = writeFrame_.load(std::memory_order_relaxed);
        const uint32_t beforeWrap = std::min(frames, slots - start);

        std::copy_n(samples.data(), beforeWrap * channels_, samples_.data() + static_cast<size_t>(start) * channels_);
        std::copy_n(samples.data() + static_cast<size_t>(beforeWrap) * channels_, (frames - beforeWrap) * channels_,
                    samples_.data());

        writeFrame_.store((start + frames) % slots, std::memory_order_release);
        return frames;
    }

    void StreamBuffer::markEnded()
    {
        ended_.store(true, std::memory_order_release);
    }

    uint32_t StreamBuffer::read(const std::span<float> samples)
    {
        const uint32_t start = readFrame_.load(std::memory_order_relaxed);
        const uint32_t available = usedFrames(start, writeFrame_.load(std::memory_order_acquire));
        const auto frames = static_cast<uint32_t>(std::min<size_t>(samples.size() / channels_, available));
        const uint32_t slots = capacityFrames_ + 1;
        const uint32_t beforeWrap = std::min(frames, slots - start);

        std::copy_n(samples_.data() + static_cast<size_t>(start) * channels_, beforeWrap * channels_, samples.data());
        std::copy_n(samples_.data(), (frames - beforeWrap) * channels_,
                    samples.data() + static_cast<size_t>(beforeWrap) * channels_);

        readFrame_.store((start + frames) % slots, std::memory_order_release);
        return frames;
    }

    bool StreamBuffer::ended() const
    {
        // The mark is loaded first: once it is seen, every frame written before it is visible too.
        return ended_.load(std::memory_order_acquire) &&
               readFrame_.load(std::memory_order_relaxed) == writeFrame_.load(std::memory_order_acquire);
    }

    uint32_t StreamBuffer::channels() const
    {
        return channels_;
    }

    uint32_t StreamBuffer::capacityFrames() const
    {
        return capacityFrames_;
    }

    uint32_t StreamBuffer::usedFrames(const uint32_t readFrame, const uint32_t writeFrame) const
    {
        return writeFrame >= readFrame ? writeFrame - readFrame : writeFrame + capacityFrames_ + 1 - readFrame;
    }
} // namespace ngen::audio
