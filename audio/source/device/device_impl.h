// Spec: audio-device. Behaviour changes go through it.
#pragma once

#include "bank/bank_store.h"
#include "device/audio_backend.h"
#include "mixer/mixer.h"
#include "worker/worker.h"

#include <ngen/audio/audio_device.h>

#include <cstdint>
#include <expected>
#include <memory>
#include <span>
#include <string_view>
#include <variant>

namespace ngen::audio
{
    // The render function the backend calls: the mixer's render and nothing else, so the audio thread
    // never allocates or locks.
    class MixerRenderFunction final : public RenderFunction
    {
    public:
        explicit MixerRenderFunction(Mixer &mixer) : mixer_(mixer)
        {
        }

        void render(const std::span<float> output) override
        {
            mixer_.render(output);
        }

    private:
        Mixer &mixer_;
    };

    // What AudioDevice forwards to: ties the mixer, worker, bank store and output backend together.
    // Game thread only, but for the mixer's render, which the backend calls on the audio thread.
    class DeviceImpl
    {
    public:
        // Validates `desc`, then starts `backend`; its failure is returned as it is.
        [[nodiscard]] static std::expected<std::unique_ptr<DeviceImpl>, Error> create(
            const AudioDeviceDesc &desc, std::unique_ptr<AudioBackend> backend);

        // Stops the backend, then frees the banks, then stops the worker, then frees the mixer: the bank
        // store needs the worker alive to discard its jobs.
        ~DeviceImpl();
        DeviceImpl(const DeviceImpl &) = delete;
        DeviceImpl &operator=(const DeviceImpl &) = delete;

        [[nodiscard]] std::expected<BankLoad, Error> loadBank(std::span<const BankEntry> entries);
        void unloadBank(Handle<Bank> bank);
        [[nodiscard]] std::expected<BankState, Error> bankState(Handle<Bank> bank) const;

        Handle<Voice> play(Handle<Sound> sound, const PlayParams &params = {});
        void stop(Handle<Voice> voice);
        void setVolume(Handle<Voice> voice, float volume);
        void setPitch(Handle<Voice> voice, float pitch);
        void setPan(Handle<Voice> voice, float pan);
        void setPosition(Handle<Voice> voice, Vec3 position);
        void setListener(const Listener &listener);
        [[nodiscard]] bool isPlaying(Handle<Voice> voice) const;

        void setBusVolume(BusId bus, float volume);
        void setMasterVolume(float volume);

        void update();

    private:
        DeviceImpl(const AudioDeviceDesc &desc, std::unique_ptr<Worker> worker, std::unique_ptr<AudioBackend> backend);

        // Sends a command for a control; reports a full queue as a warning naming `call`.
        void sendControl(std::string_view call, const MixerCommand &command);
        void report(Severity severity, std::string_view message) const;

        void handle(const VoiceEnded &ended);
        void handle(const BankReleased &released);
        void handle(BackendNotice notice);

        MessageSink sink_;
        uint32_t busCount_;
        uint32_t maxVoices_;
        uint64_t underruns_ = 0; // the mixer's underrunCount at the last update

        // Declared in the order they are built; the destructor stops the backend before any is freed.
        Mixer mixer_;
        std::unique_ptr<Worker> worker_;
        BankStore banks_;
        HandlePool<Voice, std::monostate> voices_; // live until update() takes their VoiceEnded
        MixerRenderFunction render_;
        std::unique_ptr<AudioBackend> backend_;
    };
} // namespace ngen::audio
