// Spec: audio-device. Behaviour changes go through it.
#pragma once

#include <ngen/error.h>

#include <expected>
#include <span>
#include <vector>

namespace ngen::audio
{
    // What the backend calls on the audio thread for each block of output: 48 kHz interleaved stereo
    // float, 2 floats per frame, which it overwrites. It must never allocate, lock, wait or do I/O.
    class RenderFunction
    {
    public:
        RenderFunction() = default;
        RenderFunction(const RenderFunction &) = delete;
        RenderFunction &operator=(const RenderFunction &) = delete;
        virtual ~RenderFunction() = default;

        virtual void render(std::span<float> output) = 0;
    };

    // Something that happened to the output since the game thread last asked.
    enum class BackendNotice
    {
        Rerouted, // now playing on the new system default device
        Stopped,  // stopped by the system, not by stop()
    };

    // The output: pulls 48 kHz stereo float blocks from a render function and reports what happened to
    // it. Every call is made from the game thread.
    class AudioBackend
    {
    public:
        AudioBackend() = default;
        AudioBackend(const AudioBackend &) = delete;
        AudioBackend &operator=(const AudioBackend &) = delete;
        virtual ~AudioBackend() = default;

        // Starts pulling blocks from `render`, which must outlive the backend or its stop(). Starting
        // again after a stop, by stop() or by the system, is allowed.
        [[nodiscard]] virtual std::expected<void, Error> start(RenderFunction &render) = 0;
        // Once it returns, `render` is not called again until the next start. Stopping a backend that
        // isn't running does nothing.
        virtual void stop() = 0;
        // The reroutes and system stops since the last call, in no particular order between kinds.
        [[nodiscard]] virtual std::vector<BackendNotice> takeNotices() = 0;
    };
} // namespace ngen::audio
