// Spec: audio-device. Behaviour changes go through it.
#include "device/miniaudio_backend.h"

#include "miniaudio_error.h"
#include "mixer/mixer.h"

namespace ngen::audio
{
    MiniaudioBackend::~MiniaudioBackend()
    {
        if (initialised_)
        {
            stop();
            ma_device_uninit(&device_);
        }
    }

    std::expected<void, Error> MiniaudioBackend::start(RenderFunction &render)
    {
        // The device may still be running (miniaudio restarts it itself on a reroute), so onData may
        // be reading this.
        render_.store(&render, std::memory_order_release);
        if (!initialised_)
        {
            ma_device_config config = ma_device_config_init(ma_device_type_playback);
            config.playback.format = ma_format_f32;
            config.playback.channels = 2;
            config.sampleRate = kSampleRate;
            config.dataCallback = onData;
            config.notificationCallback = onNotification;
            config.pUserData = this;
            // A null device ID is the system default, which miniaudio follows as it changes.
            if (const ma_result result = ma_device_init(nullptr, &config, &device_); result != MA_SUCCESS)
            {
                return std::unexpected(maError("ma_device_init", result));
            }
            initialised_ = true;
        }

        stopRequested_.store(false, std::memory_order_relaxed);
        if (const ma_result result = ma_device_start(&device_); result != MA_SUCCESS)
        {
            return std::unexpected(maError("ma_device_start", result));
        }
        return {};
    }

    void MiniaudioBackend::stop()
    {
        if (!initialised_)
        {
            return;
        }
        stopRequested_.store(true, std::memory_order_relaxed);
        // It fails only for a device that isn't initialised, and this one is.
        (void)ma_device_stop(&device_);
    }

    std::vector<BackendNotice> MiniaudioBackend::takeNotices()
    {
        std::vector<BackendNotice> notices(reroutes_.exchange(0, std::memory_order_relaxed), BackendNotice::Rerouted);
        if (systemStopped_.exchange(false, std::memory_order_relaxed))
        {
            notices.push_back(BackendNotice::Stopped);
        }
        return notices;
    }

    void MiniaudioBackend::onData(ma_device *const device, void *const output, const void *, const ma_uint32 frameCount)
    {
        const auto &self = *static_cast<const MiniaudioBackend *>(device->pUserData);
        const std::span<float> block(static_cast<float *>(output), static_cast<size_t>(frameCount) * 2);
        self.render_.load(std::memory_order_acquire)->render(block);
    }

    void MiniaudioBackend::onNotification(const ma_device_notification *const notification)
    {
        auto &self = *static_cast<MiniaudioBackend *>(notification->pDevice->pUserData);
        switch (notification->type)
        {
        case ma_device_notification_type_rerouted:
            self.reroutes_.fetch_add(1, std::memory_order_relaxed);
            break;
        case ma_device_notification_type_stopped:
            if (!self.stopRequested_.load(std::memory_order_relaxed))
            {
                self.systemStopped_.store(true, std::memory_order_relaxed);
            }
            break;
        default:
            break;
        }
    }
} // namespace ngen::audio
