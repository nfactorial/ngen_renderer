// Spec: audio-device. Behaviour changes go through it.
#pragma once

#include <ngen/audio/bank.h>
#include <ngen/audio/types.h>
#include <ngen/error.h>
#include <ngen/handle.h>

#include <cstddef>
#include <cstdint>
#include <expected>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace ngen::audio
{
    enum class Severity
    {
        Warning,
        Error,
    };

    // Where the device's diagnostics go; ngen_audio prints nothing itself. Called on the game thread,
    // from inside AudioDevice calls.
    using MessageSink = std::function<void(Severity, std::string_view)>;

    struct AudioDeviceDesc
    {
        std::vector<std::string> buses; // a bus's BusId is its index here
        uint32_t maxVoices = 64;
        size_t memoryBudget = size_t{64} * 1024 * 1024; // bytes of decoded sound and stream buffers
        MessageSink messageSink; // empty: diagnostics are discarded
    };

    // Where a spatial voice is, and the distances its gain falls over: full gain within minDistance, none
    // from maxDistance.
    struct SpatialParams
    {
        Vec3 position;
        float minDistance = 1.0F;
        float maxDistance = 50.0F;
    };

    // Volume is multiplied with the entry's; the mixer clamps pitch and pan. A play with `spatial` set
    // makes a spatial voice, whose gain and pan come from where it is against the listener, so `pan` is
    // unused.
    struct PlayParams
    {
        float volume = 1.0F;
        float pitch = 1.0F;
        float pan = 0.0F;
        std::optional<SpatialParams> spatial;
    };

    class DeviceImpl;

    // ngen_audio's public face: plays the sounds of loaded banks on the system's default output,
    // following it when the default changes. Every call is made from one game thread, which calls
    // update() once a frame.
    class AudioDevice
    {
    public:
        // InvalidArgument for no buses, maxVoices 0 or a memoryBudget of 0; a backend failure names the
        // miniaudio function and its result.
        [[nodiscard]] static std::expected<AudioDevice, Error> create(const AudioDeviceDesc &desc);

        // Stops the output, then frees every bank.
        ~AudioDevice();
        AudioDevice(AudioDevice &&other) noexcept;
        AudioDevice &operator=(AudioDevice &&other) noexcept;
        AudioDevice(const AudioDevice &) = delete;
        AudioDevice &operator=(const AudioDevice &) = delete;

        // Loads the bank in the background. InvalidArgument, naming the entry, for an entry whose bus is
        // not one of the device's, and for the entries the bank itself rejects.
        [[nodiscard]] std::expected<BankLoad, Error> loadBank(std::span<const BankEntry> entries);
        // The bank and its sounds' handles are stale at once; its memory is freed once the mixer has let
        // go of it, at a later update(). A null or stale handle is ignored.
        void unloadBank(Handle<Bank> bank);
        // Loading or Ready; the load's error once it failed; InvalidArgument for a null or stale handle.
        [[nodiscard]] std::expected<BankState, Error> bankState(Handle<Bank> bank) const;

        // A null handle when the sound can't be played (its bank isn't Ready, the handle is stale, the
        // command queue is full, no voice handle is left, a parameter isn't finite, or spatial params are
        // invalid: a position or distance not finite, a minDistance of 0 or less, or a maxDistance not
        // above minDistance); the reason goes to the message sink. The handle stays live until the update() after the voice ends.
        Handle<Voice> play(Handle<Sound> sound, const PlayParams &params = {});

        // Controls ignore a null or stale voice handle, and ignore a value that isn't finite, reporting
        // it as a warning.
        void stop(Handle<Voice> voice);
        void setVolume(Handle<Voice> voice, float volume);
        void setPitch(Handle<Voice> voice, float pitch);
        void setPan(Handle<Voice> voice, float pan);
        // Moves a spatial voice; passed on to a voice that isn't spatial, which ignores it.
        void setPosition(Handle<Voice> voice, Vec3 position);
        // Where spatial voices are heard from. Ignored, with a warning, when a value isn't finite,
        // `forward` or `up` has zero length or is too small or large to use, or the two are parallel.
        void setListener(const Listener &listener);
        // Whether the handle is live: true from play until the update() that takes the voice's end.
        [[nodiscard]] bool isPlaying(Handle<Voice> voice) const;

        // Ignore a value that isn't finite, and a bus that isn't one of the device's, reporting it as a
        // warning.
        void setBusVolume(BusId bus, float volume);
        void setMasterVolume(float volume);

        // Once a frame: finishes loads, frees ended voices' handles and released banks, and reports
        // stream underruns, streams that ended early and output reroutes to the message sink, restarting
        // an output the system stopped.
        void update();

    private:
        explicit AudioDevice(std::unique_ptr<DeviceImpl> impl);

        std::unique_ptr<DeviceImpl> impl_;
    };
} // namespace ngen::audio
