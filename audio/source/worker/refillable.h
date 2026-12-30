// Spec: audio-worker. Behaviour changes go through it.
#pragma once

namespace ngen::audio
{
    // Something the worker keeps topped up while it is registered with it.
    class Refillable
    {
    public:
        Refillable() = default;
        Refillable(const Refillable &) = delete;
        Refillable &operator=(const Refillable &) = delete;
        virtual ~Refillable() = default;

        // Called only on the worker thread, never concurrently with itself.
        virtual void refill() = 0;
    };
} // namespace ngen::audio
