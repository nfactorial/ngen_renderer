// Spec: audio-mixer. Behaviour changes go through it.
#pragma once

#include <algorithm>
#include <cstdint>

namespace ngen::audio
{
    // How many frames a gain change takes to reach its target (≈5 ms at 48 kHz).
    inline constexpr uint32_t kRampFrames = 256;

    // A gain that moves linearly from its current value to a new target over kRampFrames frames.
    // Offsets count frames from the start of the block being rendered; the first frame of a ramp
    // already moves toward the target, and its frame kRampFrames - 1 reaches it.
    class GainRamp
    {
    public:
        explicit GainRamp(const float value) : from_(value), target_(value)
        {
        }

        // Starts a ramp from the gain reached so far to `target`.
        void setTarget(const float target)
        {
            from_ = valueAfter(elapsed_);
            target_ = target;
            elapsed_ = 0;
        }

        // The gain applied to the frame `offset` frames into the block.
        [[nodiscard]] float valueAt(const uint32_t offset) const
        {
            return valueAfter(static_cast<uint64_t>(elapsed_) + offset + 1);
        }

        // Whether the frame `offset` frames into the block is at the target.
        [[nodiscard]] bool reachesTargetAt(const uint32_t offset) const
        {
            return static_cast<uint64_t>(elapsed_) + offset + 1 >= kRampFrames;
        }

        [[nodiscard]] float target() const
        {
            return target_;
        }

        // Moves past a rendered block of `frames` frames.
        void advance(const uint32_t frames)
        {
            elapsed_ = std::min(frames, kRampFrames - elapsed_) + elapsed_;
        }

    private:
        [[nodiscard]] float valueAfter(const uint64_t frames) const
        {
            if (frames >= kRampFrames)
            {
                return target_;
            }
            return from_ + (target_ - from_) * (static_cast<float>(frames) / static_cast<float>(kRampFrames));
        }

        float from_;
        float target_;
        uint32_t elapsed_ = kRampFrames; // frames since the ramp started, up to kRampFrames
    };
} // namespace ngen::audio
