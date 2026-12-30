// Spec: audio-mixer. Behaviour changes go through it.
#include "mixer/mixer.h"

#include "mixer/vec3_math.h"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <type_traits>

namespace ngen::audio
{
    // Queued by copy on one thread and read on another: copying must not allocate.
    static_assert(std::is_trivially_copyable_v<MixerCommand>);
    static_assert(std::is_trivially_copyable_v<MixerEvent>);

    namespace
    {
        struct Frame
        {
            float left = 0.0F;
            float right = 0.0F;
        };

        enum class FrameStatus
        {
            Ready,   // the frame was read
            Missing, // a streamed voice's buffer doesn't have it yet
            Ended,   // past the last frame of the sound
        };

        enum class BlockOutcome
        {
            Played,
            Underran, // a streamed voice ran out of frames; the rest of its block is silent
            Finished,
            Stopped,
        };

        // A mono source's sample goes to both sides.
        Frame loadFrame(const float *const samples, const uint32_t channels)
        {
            return Frame{samples[0], samples[channels - 1]};
        }

        Frame lerp(const Frame &a, const Frame &b, const float t)
        {
            return Frame{a.left + (b.left - a.left) * t, a.right + (b.right - a.right) * t};
        }

        float fraction(const double position, const uint64_t index)
        {
            return static_cast<float>(position - static_cast<double>(index));
        }

        // Reads a ResidentSound at a fractional position. Past the last frame a looping sound reads
        // from frame 0 and a non-looping one reads 0, so a loop interpolates from its last frame into
        // its first.
        struct ResidentReader
        {
            const ResidentSound &sound;
            bool looping;

            [[nodiscard]] FrameStatus read(const double position, Frame &frame) const
            {
                const auto index = static_cast<uint64_t>(position);
                if (index >= sound.frameCount)
                {
                    return FrameStatus::Ended;
                }
                const uint64_t next = looping && index + 1 == sound.frameCount ? 0 : index + 1;
                frame = lerp(frameAt(index), frameAt(next), fraction(position, index));
                return FrameStatus::Ready;
            }

            // A looping position wraps into the sound, so it never reads Ended.
            [[nodiscard]] double advance(const double position, const float pitch) const
            {
                const double next = position + pitch;
                const auto frameCount = static_cast<double>(sound.frameCount);
                return looping && next >= frameCount ? std::fmod(next, frameCount) : next;
            }

        private:
            [[nodiscard]] Frame frameAt(const uint64_t index) const
            {
                return index < sound.frameCount ? loadFrame(sound.frames + index * sound.channels, sound.channels)
                                                : Frame{};
            }
        };

        // Reads a StreamBuffer at a fractional position, taking frames from it into the voice's
        // window as the position reaches them. A frame the buffer doesn't have yet is Missing, and is
        // read again on the next call; past the end of a stream marked ended, frames read 0.
        struct StreamReader
        {
            StreamBuffer &buffer;
            StreamWindow &window;

            [[nodiscard]] FrameStatus read(const double position, Frame &frame)
            {
                const auto index = static_cast<uint64_t>(position);
                if (!load(index))
                {
                    return buffer.ended() ? FrameStatus::Ended : FrameStatus::Missing;
                }

                const float t = fraction(position, index);
                Frame next;
                if (t > 0.0F)
                {
                    if (load(index + 1))
                    {
                        next = windowFrame(index + 1);
                    }
                    else if (!buffer.ended())
                    {
                        return FrameStatus::Missing;
                    }
                }
                // Read after loading the next frame, which may have moved this one in the window.
                frame = lerp(windowFrame(index), next, t);
                return FrameStatus::Ready;
            }

            [[nodiscard]] static double advance(const double position, const float pitch)
            {
                return position + pitch;
            }

        private:
            // Takes frames from the buffer until the window holds frame `index`, discarding frames
            // before index - 1. False when the buffer runs out first.
            bool load(const uint64_t index)
            {
                while (window.first + window.count <= index)
                {
                    if (window.count == 2)
                    {
                        std::copy_n(window.samples.begin() + 2, 2, window.samples.begin());
                        ++window.first;
                        window.count = 1;
                    }
                    const std::span<float> slot{window.samples.data() + window.count * 2, buffer.channels()};
                    if (buffer.read(slot) == 0)
                    {
                        return false;
                    }
                    ++window.count;
                }
                return true;
            }

            [[nodiscard]] Frame windowFrame(const uint64_t index) const
            {
                return loadFrame(window.samples.data() + (index - window.first) * 2, buffer.channels());
            }
        };

        ResidentReader makeReader(const ResidentSound &sound, const VoiceSlot &slot)
        {
            return ResidentReader{sound, slot.looping};
        }

        // A stream loops in whatever writes it, so a streamed voice ignores `looping`.
        StreamReader makeReader(StreamBuffer *const buffer, VoiceSlot &slot)
        {
            return StreamReader{*buffer, slot.window};
        }

        uint32_t channelsOf(const ResidentSound &sound)
        {
            return sound.channels;
        }

        uint32_t channelsOf(const StreamBuffer *const buffer)
        {
            return buffer->channels();
        }

        // A mono source is panned with constant power; a stereo source is balanced.
        PanGains panGains(const uint32_t channels, const float pan)
        {
            const float clamped = std::clamp(pan, -1.0F, 1.0F);
            if (channels == 1)
            {
                const float theta = (clamped + 1.0F) * std::numbers::pi_v<float> / 4.0F;
                return PanGains{std::cos(theta), std::sin(theta)};
            }
            return PanGains{clamped > 0.0F ? 1.0F - clamped : 1.0F, clamped < 0.0F ? 1.0F + clamped : 1.0F};
        }

        // The distance gain and pan (a position across the listener's right axis, -1 to 1) of a
        // spatial voice, and the step that moves them on to the next block: the last block's values
        // become the ones the new block starts from, except in a voice's first block.
        void updateSpatial(SpatialState &spatial, const ListenerFrame &listener)
        {
            const Vec3 offset = spatial.position - listener.position;
            const float distance = length(offset);
            const bool finite = std::isfinite(distance);

            float gain = 1.0F;
            if (!finite || distance >= spatial.maxDistance)
            {
                gain = 0.0F;
            }
            else if (distance > spatial.minDistance)
            {
                gain = spatial.minDistance / distance;
            }

            const bool first = spatial.firstBlock;
            // A distance too large for a float is infinite, and inf / inf would be a NaN pan: the
            // gain is 0 and the pan is held at the last one computed.
            float pan = 0.0F;
            if (!finite)
            {
                pan = first ? 0.0F : spatial.pan;
            }
            else if (distance > 0.0F)
            {
                pan = dot(offset, listener.right) / distance;
            }

            spatial.previousDistanceGain = first ? gain : spatial.distanceGain;
            spatial.previousPan = first ? pan : spatial.pan;
            spatial.distanceGain = gain;
            spatial.pan = pan;
            spatial.firstBlock = false;
        }

        float clampPitch(const float pitch)
        {
            return std::clamp(pitch, kPitchMin, kPitchMax);
        }

        // Mixes one voice's block into `output`, stopping at the frame where it ends.
        template <typename Reader>
        BlockOutcome mixBlock(VoiceSlot &slot, Reader reader, const GainRamp &bus, const GainRamp &master,
                              const std::span<float> output)
        {
            const auto frameCount = static_cast<uint32_t>(output.size() / 2);
            bool underran = false;
            for (uint32_t i = 0; i < frameCount; ++i)
            {
                if (!underran)
                {
                    Frame frame;
                    const FrameStatus status = reader.read(slot.position, frame);
                    if (status == FrameStatus::Ended)
                    {
                        return BlockOutcome::Finished;
                    }
                    if (status == FrameStatus::Missing)
                    {
                        // The voice keeps its place: the position doesn't move until the frame arrives.
                        underran = true;
                    }
                    else
                    {
                        float gain = slot.gain.valueAt(i) * bus.valueAt(i) * master.valueAt(i);
                        PanGains pan = slot.pan;
                        if (slot.spatial.enabled)
                        {
                            // Moves from the previous block's value to this block's, reaching it on the last frame.
                            const float t = static_cast<float>(i + 1) / static_cast<float>(frameCount);
                            const SpatialState &spatial = slot.spatial;
                            gain *= spatial.previousDistanceGain + (spatial.distanceGain - spatial.previousDistanceGain) * t;
                            pan = panGains(slot.channels,
                                           spatial.previousPan + (spatial.pan - spatial.previousPan) * t);
                        }
                        output[2 * i] += frame.left * gain * pan.left;
                        output[2 * i + 1] += frame.right * gain * pan.right;
                        slot.position = reader.advance(slot.position, slot.pitch);
                    }
                }
                // Checked through an underrun too, so a stopping voice whose stream starves still ends.
                if (slot.stopping && slot.gain.reachesTargetAt(i))
                {
                    return BlockOutcome::Stopped;
                }
            }
            slot.gain.advance(frameCount);
            return underran ? BlockOutcome::Underran : BlockOutcome::Played;
        }

        bool isActive(const VoiceSlot &slot)
        {
            return !slot.voice.isNull();
        }

        // The oldest active voice the predicate accepts, or nullptr.
        template <typename Predicate>
        VoiceSlot *findOldest(std::vector<VoiceSlot> &slots, const Predicate &accepts)
        {
            VoiceSlot *oldest = nullptr;
            for (VoiceSlot &slot : slots)
            {
                if (isActive(slot) && accepts(slot) && (oldest == nullptr || slot.startOrder < oldest->startOrder))
                {
                    oldest = &slot;
                }
            }
            return oldest;
        }

        // The quietest active voice the predicate accepts, the oldest on a tie, or nullptr. Quietness
        // is the voice's volume × its bus's volume × its distance gain, as set: the targets of their
        // ramps and the distance gain last computed, so a voice still ramping in isn't taken for quiet,
        // and a stopping voice counts as silent.
        template <typename Predicate>
        VoiceSlot *findQuietest(std::vector<VoiceSlot> &slots, const std::vector<GainRamp> &buses,
                                const Predicate &accepts)
        {
            VoiceSlot *quietest = nullptr;
            float quietestLevel = 0.0F;
            for (VoiceSlot &slot : slots)
            {
                if (!isActive(slot) || !accepts(slot))
                {
                    continue;
                }
                const float level = slot.gain.target() * buses[slot.bus].target() * slot.spatial.distanceGain;
                if (quietest == nullptr || level < quietestLevel ||
                    (level == quietestLevel && slot.startOrder < quietest->startOrder))
                {
                    quietest = &slot;
                    quietestLevel = level;
                }
            }
            return quietest;
        }
    } // namespace

    Mixer::Mixer(const MixerDesc &desc)
        : slots_(desc.maxVoices), buses_(desc.busCount, GainRamp{1.0F}), commands_(desc.queueCapacity),
          events_(2 * desc.maxVoices + desc.queueCapacity)
    {
    }

    bool Mixer::send(const MixerCommand &command)
    {
        return commands_.push(command);
    }

    bool Mixer::receive(MixerEvent &event)
    {
        return events_.pop(event);
    }

    uint64_t Mixer::underrunCount() const
    {
        return underruns_.load(std::memory_order_relaxed);
    }

    void Mixer::render(const std::span<float> output)
    {
        MixerCommand command;
        while (commands_.pop(command))
        {
            std::visit([this](const auto &alternative) { apply(alternative); }, command);
        }

        std::ranges::fill(output, 0.0F);
        for (VoiceSlot &slot : slots_)
        {
            if (isActive(slot))
            {
                if (slot.spatial.enabled)
                {
                    updateSpatial(slot.spatial, listener_);
                }
                mixVoice(slot, output);
            }
        }

        const auto frameCount = static_cast<uint32_t>(output.size() / 2);
        for (GainRamp &bus : buses_)
        {
            bus.advance(frameCount);
        }
        master_.advance(frameCount);
    }

    void Mixer::apply(const Play &play)
    {
        if (play.maxConcurrent > 0)
        {
            const auto ofSound = [&play](const VoiceSlot &slot) { return slot.soundId == play.soundId; };
            const auto playing = static_cast<uint32_t>(std::ranges::count_if(
                slots_, [&ofSound](const VoiceSlot &slot) { return isActive(slot) && ofSound(slot); }));
            if (playing >= play.maxConcurrent)
            {
                switch (play.onLimit)
                {
                case LimitPolicy::Ignore:
                    emit(VoiceEnded{play.voice, EndReason::Dropped});
                    return;
                case LimitPolicy::StopOldest:
                    end(*findOldest(slots_, ofSound), EndReason::Stolen);
                    break;
                case LimitPolicy::StopQuietest:
                    end(*findQuietest(slots_, buses_, ofSound), EndReason::Stolen);
                    break;
                }
            }
        }

        const auto freeSlot = std::ranges::find_if(slots_, [](const VoiceSlot &slot) { return !isActive(slot); });
        VoiceSlot *slot = freeSlot != slots_.end() ? &*freeSlot : nullptr;
        if (slot == nullptr)
        {
            slot = findQuietest(slots_, buses_,
                                [&play](const VoiceSlot &candidate) { return candidate.priority <= play.priority; });
            if (slot == nullptr)
            {
                emit(VoiceEnded{play.voice, EndReason::Dropped});
                return;
            }
            end(*slot, EndReason::Stolen);
        }
        start(*slot, play);
    }

    void Mixer::apply(const Stop &stop)
    {
        VoiceSlot *const slot = findVoice(stop.voice);
        if (slot != nullptr && !slot->stopping)
        {
            slot->stopping = true;
            slot->gain.setTarget(0.0F);
        }
    }

    void Mixer::apply(const SetVolume &setVolume)
    {
        // A stopping voice keeps ramping to silence.
        VoiceSlot *const slot = findVoice(setVolume.voice);
        if (slot != nullptr && !slot->stopping)
        {
            slot->gain.setTarget(setVolume.volume);
        }
    }

    void Mixer::apply(const SetPitch &setPitch)
    {
        if (VoiceSlot *const slot = findVoice(setPitch.voice))
        {
            slot->pitch = clampPitch(setPitch.pitch);
        }
    }

    void Mixer::apply(const SetPan &setPan)
    {
        // A spatial voice's pan comes from the listener.
        if (VoiceSlot *const slot = findVoice(setPan.voice); slot != nullptr && !slot->spatial.enabled)
        {
            slot->pan = panGains(slot->channels, setPan.pan);
        }
    }

    void Mixer::apply(const SetPosition &setPosition)
    {
        if (VoiceSlot *const slot = findVoice(setPosition.voice))
        {
            slot->spatial.position = setPosition.position;
        }
    }

    void Mixer::apply(const SetListener &setListener)
    {
        const Listener &listener = setListener.listener;
        listener_.position = listener.position;
        listener_.right = normalise(cross(normalise(listener.forward), listener.up));
    }

    void Mixer::apply(const SetBusVolume &setBusVolume)
    {
        buses_[setBusVolume.bus].setTarget(setBusVolume.volume);
    }

    void Mixer::apply(const SetMasterVolume &setMasterVolume)
    {
        master_.setTarget(setMasterVolume.volume);
    }

    void Mixer::apply(const ReleaseBank &releaseBank)
    {
        for (VoiceSlot &slot : slots_)
        {
            if (isActive(slot) && slot.bankId == releaseBank.bankId)
            {
                end(slot, EndReason::Released);
            }
        }
        emit(BankReleased{releaseBank.bankId});
    }

    void Mixer::start(VoiceSlot &slot, const Play &play)
    {
        const uint32_t channels = std::visit([](const auto &source) { return channelsOf(source); }, play.source);
        slot = VoiceSlot{
            .voice = play.voice,
            .source = play.source,
            .channels = channels,
            .bus = play.bus,
            .soundId = play.soundId,
            .bankId = play.bankId,
            .pitch = clampPitch(play.pitch),
            .pan = panGains(channels, play.pan),
            .spatial = {.enabled = play.spatial,
                        .position = play.position,
                        .minDistance = play.minDistance,
                        .maxDistance = play.maxDistance},
            .looping = play.looping,
            .priority = play.priority,
            .startOrder = nextStartOrder_++,
        };
        slot.gain.setTarget(play.volume);
        if (slot.spatial.enabled)
        {
            // Computed now so a voice taking part in this block's stealing has its distance gain; the
            // block's own computation, after every command, replaces it.
            updateSpatial(slot.spatial, listener_);
            slot.spatial.firstBlock = true;
        }
    }

    void Mixer::mixVoice(VoiceSlot &slot, const std::span<float> output)
    {
        const BlockOutcome outcome = std::visit(
            [&](const auto &source) { return mixBlock(slot, makeReader(source, slot), buses_[slot.bus], master_, output); },
            slot.source);

        switch (outcome)
        {
        case BlockOutcome::Played:
            slot.underrunning = false;
            break;
        case BlockOutcome::Underran:
            if (!slot.underrunning)
            {
                slot.underrunning = true;
                underruns_.fetch_add(1, std::memory_order_relaxed);
            }
            break;
        case BlockOutcome::Finished:
            end(slot, EndReason::Finished);
            break;
        case BlockOutcome::Stopped:
            end(slot, EndReason::Stopped);
            break;
        }
    }

    void Mixer::end(VoiceSlot &slot, const EndReason reason)
    {
        emit(VoiceEnded{slot.voice, reason});
        slot.voice = {};
    }

    void Mixer::emit(const MixerEvent &event)
    {
        // The event queue holds more events than can be pending (see MixerDesc), so a push can't fail.
        static_cast<void>(events_.push(event));
    }

    VoiceSlot *Mixer::findVoice(const Handle<Voice> voice)
    {
        const auto found =
            std::ranges::find_if(slots_, [voice](const VoiceSlot &slot) { return isActive(slot) && slot.voice == voice; });
        return found != slots_.end() ? &*found : nullptr;
    }
} // namespace ngen::audio
