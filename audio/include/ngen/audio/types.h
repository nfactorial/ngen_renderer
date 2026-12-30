// Spec: audio-mixer. Behaviour changes go through it.
#pragma once

namespace ngen::audio
{
    // Tag for Handle<Voice>: one playing instance of a sound.
    struct Voice;

    // What a play does when its sound already has its limit of voices playing.
    enum class LimitPolicy
    {
        Ignore,       // the new play is dropped
        StopOldest,   // the sound's oldest voice is stolen
        StopQuietest, // the sound's quietest voice is stolen, the oldest on a tie
    };

    // A point or direction in space. Space is right-handed. Held here until a shared maths library exists.
    struct Vec3
    {
        float x = 0.0F;
        float y = 0.0F;
        float z = 0.0F;

        friend bool operator==(const Vec3 &, const Vec3 &) = default;
    };

    // Where spatial voices are heard from. The listener's right axis is forward × up. The caller
    // guarantees `forward` and `up` are finite, non-zero and not parallel.
    struct Listener
    {
        Vec3 position;
        Vec3 forward{0.0F, 0.0F, -1.0F};
        Vec3 up{0.0F, 1.0F, 0.0F};

        friend bool operator==(const Listener &, const Listener &) = default;
    };
} // namespace ngen::audio
