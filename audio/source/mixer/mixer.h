// Spec: audio-mixer. Behaviour changes go through it.
#pragma once

#include "mixer/gain_ramp.h"
#include "mixer/spsc_queue.h"
#include "mixer/stream_buffer.h"
#include "mixer/voice.h"

#include <ngen/audio/types.h>
#include <ngen/handle.h>

#include <atomic>
#include <cstdint>
#include <span>
#include <variant>
#include <vector>

namespace ngen::audio
{
    // The mixer's sample rate, which every decoded sound is converted to and the output device runs at.
    inline constexpr uint32_t kSampleRate = 48000;

    // Pitch is a playback-rate ratio, clamped to [kPitchMin, kPitchMax].
    inline constexpr float kPitchMin = 0.25F;
    inline constexpr float kPitchMax = 4.0F;

    // Commands, sent by the game thread and applied at the start of the next block.

    // Starts a voice. The caller guarantees `voice` is non-null and held by no current voice, `bus`
    // is below the mixer's busCount, the source has 1 or 2 channels, and every value is finite.
    struct Play
    {
        Handle<Voice> voice;
        SoundSource source;
        uint32_t bus = 0;
        uint64_t soundId = 0;
        uint64_t bankId = 0;
        float volume = 1.0F;
        float pitch = 1.0F;
        float pan = 0.0F;
        bool looping = false;
        int32_t priority = 0;
        uint32_t maxConcurrent = 0; // 0 means no limit
        LimitPolicy onLimit = LimitPolicy::Ignore;
        // A spatial voice's gain and pan come from its distance and direction to the listener, and its
        // own `pan` is unused. The caller guarantees 0 < minDistance < maxDistance, all finite. The
        // position and distances are ignored when not spatial.
        bool spatial = false;
        Vec3 position;
        float minDistance = 1.0F;
        float maxDistance = 50.0F;
    };

    // Ramps the voice to silence, then ends it.
    struct Stop
    {
        Handle<Voice> voice;
    };

    struct SetVolume
    {
        Handle<Voice> voice;
        float volume = 1.0F;
    };

    struct SetPitch
    {
        Handle<Voice> voice;
        float pitch = 1.0F;
    };

    struct SetPan
    {
        Handle<Voice> voice;
        float pan = 0.0F;
    };

    // Moves a spatial voice; does nothing to a non-spatial one.
    struct SetPosition
    {
        Handle<Voice> voice;
        Vec3 position;
    };

    // The listener spatial voices are heard from.
    struct SetListener
    {
        Listener listener;
    };

    struct SetBusVolume
    {
        uint32_t bus = 0;
        float volume = 1.0F;
    };

    struct SetMasterVolume
    {
        float volume = 1.0F;
    };

    // Ends every voice of the bank at once, then emits BankReleased.
    struct ReleaseBank
    {
        uint64_t bankId = 0;
    };

    using MixerCommand =
        std::variant<Play, Stop, SetVolume, SetPitch, SetPan, SetPosition, SetListener, SetBusVolume, SetMasterVolume,
                     ReleaseBank>;

    // Events, emitted by the audio thread and taken by the game thread.

    enum class EndReason
    {
        Finished, // reached the end of its sound
        Stopped,  // by Stop, once ramped to silence
        Stolen,   // to make room for another play
        Dropped,  // its play never started
        Released, // by ReleaseBank
    };

    // Each voice ends exactly once.
    struct VoiceEnded
    {
        Handle<Voice> voice;
        EndReason reason = EndReason::Finished;

        friend bool operator==(const VoiceEnded &, const VoiceEnded &) = default;
    };

    // After it, the mixer holds no pointer into the bank.
    struct BankReleased
    {
        uint64_t bankId = 0;

        friend bool operator==(const BankReleased &, const BankReleased &) = default;
    };

    using MixerEvent = std::variant<VoiceEnded, BankReleased>;

    struct MixerDesc
    {
        uint32_t busCount = 0;
        uint32_t maxVoices = 0;
        uint32_t queueCapacity = 0; // commands; the event queue holds 2 × maxVoices + queueCapacity
    };

    // Mixes voices into buses and the master, spatialising those that have a position against the
    // listener it holds, at 48 kHz into interleaved stereo float, applying
    // commands at the start of each block and reporting what ended. One game thread calls send,
    // receive and underrunCount; one audio thread calls render.
    class Mixer
    {
    public:
        // Allocates every voice slot and both queues. Every bus and the master start at volume 1.
        explicit Mixer(const MixerDesc &desc);

        // Game thread: queues a command. False when the queue is full, and the command is not queued.
        [[nodiscard]] bool send(const MixerCommand &command);
        // Game thread: takes the oldest event; false when there is none.
        [[nodiscard]] bool receive(MixerEvent &event);
        // Game thread: how many runs of underrunning blocks streamed voices have had since construction.
        [[nodiscard]] uint64_t underrunCount() const;

        // Audio thread: applies every queued command in order, then overwrites `output` (2 floats per
        // frame) with the mixed block. Never allocates, locks, waits or does I/O.
        void render(std::span<float> output);

    private:
        void apply(const Play &play);
        void apply(const Stop &stop);
        void apply(const SetVolume &setVolume);
        void apply(const SetPitch &setPitch);
        void apply(const SetPan &setPan);
        void apply(const SetPosition &setPosition);
        void apply(const SetListener &setListener);
        void apply(const SetBusVolume &setBusVolume);
        void apply(const SetMasterVolume &setMasterVolume);
        void apply(const ReleaseBank &releaseBank);

        void start(VoiceSlot &slot, const Play &play);
        void mixVoice(VoiceSlot &slot, std::span<float> output);
        void end(VoiceSlot &slot, EndReason reason);
        void emit(const MixerEvent &event);
        [[nodiscard]] VoiceSlot *findVoice(Handle<Voice> voice);

        std::vector<VoiceSlot> slots_;
        std::vector<GainRamp> buses_;
        GainRamp master_{1.0F};
        ListenerFrame listener_;
        SpscQueue<MixerCommand> commands_;
        SpscQueue<MixerEvent> events_;
        std::atomic<uint64_t> underruns_{0};
        uint64_t nextStartOrder_ = 0; // audio thread only
    };
} // namespace ngen::audio
