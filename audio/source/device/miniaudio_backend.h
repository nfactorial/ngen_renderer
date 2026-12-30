// Spec: audio-device. Behaviour changes go through it.
#pragma once

#include "device/audio_backend.h"

#include "miniaudio.h"

#include <atomic>
#include <cstdint>

namespace ngen::audio
{
    // The system's default output, through miniaudio's ma_device: 48 kHz stereo f32, converted by
    // miniaudio to the output's own format and rate, and rerouted by it when the default changes.
    // The device is opened by the first start.
    class MiniaudioBackend final : public AudioBackend
    {
    public:
        MiniaudioBackend() = default;
        ~MiniaudioBackend() override;

        [[nodiscard]] std::expected<void, Error> start(RenderFunction &render) override;
        void stop() override;
        [[nodiscard]] std::vector<BackendNotice> takeNotices() override;

    private:
        // Audio thread.
        static void onData(ma_device *device, void *output, const void *input, ma_uint32 frameCount);
        // miniaudio's threads: only sets the atomics below.
        static void onNotification(const ma_device_notification *notification);

        // ma_device points at this object (its callbacks' user data), so the backend never moves.
        ma_device device_{};
        bool initialised_ = false;
        // Set by start, read by onData on the audio thread, which may be running then.
        std::atomic<RenderFunction *> render_{nullptr};
        std::atomic<uint32_t> reroutes_{0};
        std::atomic<bool> systemStopped_{false};
        // miniaudio reports every stop, stop()'s own included; this tells those apart.
        std::atomic<bool> stopRequested_{false};
    };
} // namespace ngen::audio
