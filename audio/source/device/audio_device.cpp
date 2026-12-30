// Spec: audio-device. Behaviour changes go through it.
#include <ngen/audio/audio_device.h>

#include "device/device_impl.h"
#include "device/miniaudio_backend.h"

#include <utility>

namespace ngen::audio
{
    std::expected<AudioDevice, Error> AudioDevice::create(const AudioDeviceDesc &desc)
    {
        // The backend opens the output only when the device starts it, after the desc is validated.
        auto impl = DeviceImpl::create(desc, std::make_unique<MiniaudioBackend>());
        if (!impl)
        {
            return std::unexpected(std::move(impl.error()));
        }
        return AudioDevice(std::move(*impl));
    }

    AudioDevice::AudioDevice(std::unique_ptr<DeviceImpl> impl) : impl_(std::move(impl))
    {
    }

    AudioDevice::~AudioDevice() = default;
    AudioDevice::AudioDevice(AudioDevice &&other) noexcept = default;
    AudioDevice &AudioDevice::operator=(AudioDevice &&other) noexcept = default;

    std::expected<BankLoad, Error> AudioDevice::loadBank(const std::span<const BankEntry> entries)
    {
        return impl_->loadBank(entries);
    }

    void AudioDevice::unloadBank(const Handle<Bank> bank)
    {
        impl_->unloadBank(bank);
    }

    std::expected<BankState, Error> AudioDevice::bankState(const Handle<Bank> bank) const
    {
        return impl_->bankState(bank);
    }

    Handle<Voice> AudioDevice::play(const Handle<Sound> sound, const PlayParams &params)
    {
        return impl_->play(sound, params);
    }

    void AudioDevice::stop(const Handle<Voice> voice)
    {
        impl_->stop(voice);
    }

    void AudioDevice::setVolume(const Handle<Voice> voice, const float volume)
    {
        impl_->setVolume(voice, volume);
    }

    void AudioDevice::setPitch(const Handle<Voice> voice, const float pitch)
    {
        impl_->setPitch(voice, pitch);
    }

    void AudioDevice::setPan(const Handle<Voice> voice, const float pan)
    {
        impl_->setPan(voice, pan);
    }

    void AudioDevice::setPosition(const Handle<Voice> voice, const Vec3 position)
    {
        impl_->setPosition(voice, position);
    }

    void AudioDevice::setListener(const Listener &listener)
    {
        impl_->setListener(listener);
    }

    bool AudioDevice::isPlaying(const Handle<Voice> voice) const
    {
        return impl_->isPlaying(voice);
    }

    void AudioDevice::setBusVolume(const BusId bus, const float volume)
    {
        impl_->setBusVolume(bus, volume);
    }

    void AudioDevice::setMasterVolume(const float volume)
    {
        impl_->setMasterVolume(volume);
    }

    void AudioDevice::update()
    {
        impl_->update();
    }
} // namespace ngen::audio
