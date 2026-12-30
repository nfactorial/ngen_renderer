// Spec: audio-mixer. Behaviour changes go through it.
#include "mixer/mixer.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <initializer_list>
#include <numbers>
#include <ostream>
#include <utility>
#include <vector>

using namespace ngen::audio;
using ngen::Handle;

namespace ngen::audio
{
    void PrintTo(const VoiceEnded &event, std::ostream *const os)
    {
        *os << "VoiceEnded{voice " << event.voice.index << ", reason " << static_cast<int>(event.reason) << "}";
    }

    void PrintTo(const BankReleased &event, std::ostream *const os)
    {
        *os << "BankReleased{" << event.bankId << "}";
    }
} // namespace ngen::audio

namespace
{
    using Events = std::vector<MixerEvent>;

    // cos(π/4): the gain a mono source has on each side at pan 0.
    const float kCentre = std::cos(std::numbers::pi_v<float> / 4.0F);
    constexpr float kTolerance = 1e-5F;

    Handle<Voice> voiceAt(const uint32_t index)
    {
        return Handle<Voice>{index, 1};
    }

    std::vector<float> constant(const float value, const size_t frames, const uint32_t channels = 1)
    {
        return std::vector<float>(frames * channels, value);
    }

    // The test keeps `samples` alive for as long as the mixer reads it.
    ResidentSound resident(const std::vector<float> &samples, const uint32_t channels = 1)
    {
        return ResidentSound{samples.data(), channels, samples.size() / channels};
    }

    MixerDesc desc(const uint32_t maxVoices = 8)
    {
        return MixerDesc{.busCount = 2, .maxVoices = maxVoices, .queueCapacity = 16};
    }

    void sendAll(Mixer &mixer, const std::initializer_list<MixerCommand> commands)
    {
        for (const MixerCommand &command : commands)
        {
            ASSERT_TRUE(mixer.send(command));
        }
    }

    // Renders one block of `frames` frames.
    std::vector<float> render(Mixer &mixer, const uint32_t frames)
    {
        std::vector<float> output(static_cast<size_t>(frames) * 2);
        mixer.render(output);
        return output;
    }

    Events receiveAll(Mixer &mixer)
    {
        Events events;
        MixerEvent event;
        while (mixer.receive(event))
        {
            events.push_back(event);
        }
        return events;
    }

    float leftAt(const std::vector<float> &output, const size_t frame)
    {
        return output[2 * frame];
    }

    float rightAt(const std::vector<float> &output, const size_t frame)
    {
        return output[2 * frame + 1];
    }

    // A started voice's own gain, ramping from 0 to 1 over kRampFrames: its value at the voice's
    // frame `frame`, counted from the start of the block the voice started in.
    float startRamp(const size_t frame)
    {
        return std::min(1.0F, static_cast<float>(frame + 1) / static_cast<float>(kRampFrames));
    }

    // The steady (left, right) output of one voice, once every ramp has finished.
    std::pair<float, float> steadyOutput(const Play &play)
    {
        Mixer mixer(desc());
        EXPECT_TRUE(mixer.send(play));
        const std::vector<float> output = render(mixer, kRampFrames + 1);
        return {leftAt(output, kRampFrames), rightAt(output, kRampFrames)};
    }
} // namespace

// Acceptance: one mono voice of constant 0.5, volume 1, pan 0, bus and master 1.
TEST(Mixer, ConstantMonoVoiceOfHalfAtCentreOutputsHalfCosQuarterPiAfterTheRamp)
{
    Mixer mixer(desc());
    const auto sound = constant(0.5F, 4096);
    sendAll(mixer, {Play{.voice = voiceAt(1), .source = resident(sound)}});

    render(mixer, kRampFrames);
    const std::vector<float> output = render(mixer, 64);

    for (const float sample : output)
    {
        EXPECT_NEAR(sample, 0.35355F, kTolerance);
    }
}

TEST(Mixer, NewVoiceRampsFromSilenceToItsVolumeInTheBlockItStarts)
{
    Mixer mixer(desc());
    const auto sound = constant(1.0F, 4096);
    sendAll(mixer, {Play{.voice = voiceAt(1), .source = resident(sound), .volume = 0.5F}});

    const std::vector<float> output = render(mixer, kRampFrames + 16);

    EXPECT_GT(leftAt(output, 0), 0.0F);
    for (uint32_t i = 0; i < kRampFrames + 16; ++i)
    {
        EXPECT_NEAR(leftAt(output, i), 0.5F * startRamp(i) * kCentre, kTolerance) << "frame " << i;
        EXPECT_NEAR(rightAt(output, i), 0.5F * startRamp(i) * kCentre, kTolerance) << "frame " << i;
    }
}

// Acceptance: a resident sound of 100 frames, not looping, rendered in blocks of 64.
TEST(Mixer, HundredFrameSoundFinishesInTheSecondBlockOfSixtyFourWithItsLastFramesSilent)
{
    Mixer mixer(desc());
    const auto sound = constant(1.0F, 100);
    sendAll(mixer, {Play{.voice = voiceAt(1), .source = resident(sound)}});

    render(mixer, 64);
    EXPECT_EQ(receiveAll(mixer), Events{});

    const std::vector<float> second = render(mixer, 64);
    EXPECT_EQ(receiveAll(mixer), (Events{VoiceEnded{voiceAt(1), EndReason::Finished}}));
    EXPECT_GT(leftAt(second, 35), 0.0F);
    for (uint32_t i = 36; i < 64; ++i)
    {
        EXPECT_EQ(leftAt(second, i), 0.0F) << "frame " << i;
        EXPECT_EQ(rightAt(second, i), 0.0F) << "frame " << i;
    }
}

TEST(Mixer, LoopingResidentSoundContinuesFromFrameZeroWithNoGap)
{
    Mixer mixer(desc());
    const std::vector<float> sound{0.1F, 0.2F, 0.3F};
    sendAll(mixer, {Play{.voice = voiceAt(1), .source = resident(sound), .looping = true}});

    const std::vector<float> output = render(mixer, 300);

    EXPECT_EQ(receiveAll(mixer), Events{});
    for (uint32_t i = 0; i < 300; ++i)
    {
        EXPECT_NEAR(leftAt(output, i), sound[i % 3] * startRamp(i) * kCentre, kTolerance) << "frame " << i;
    }
}

TEST(Mixer, ResidentSoundOfNoFramesFinishesAtOnceEvenWhenLooping)
{
    Mixer mixer(desc());
    const std::vector<float> empty;
    sendAll(mixer, {Play{.voice = voiceAt(1), .source = resident(empty), .looping = true}});

    EXPECT_EQ(render(mixer, 64), std::vector<float>(128, 0.0F));
    EXPECT_EQ(receiveAll(mixer), (Events{VoiceEnded{voiceAt(1), EndReason::Finished}}));
}

// Acceptance: maxConcurrent 1, Ignore.
TEST(Mixer, MaxConcurrentIgnoreDropsTheNewPlayAndTheFirstKeepsPlaying)
{
    Mixer mixer(desc());
    const auto sound = constant(1.0F, 4096);
    const Play first{.voice = voiceAt(1), .source = resident(sound), .soundId = 7, .maxConcurrent = 1};
    Play second = first;
    second.voice = voiceAt(2);

    sendAll(mixer, {first});
    render(mixer, 64);
    sendAll(mixer, {second});
    const std::vector<float> output = render(mixer, kRampFrames);

    EXPECT_EQ(receiveAll(mixer), (Events{VoiceEnded{voiceAt(2), EndReason::Dropped}}));
    // One voice of 1.0 after its ramp; two would sum to twice this.
    EXPECT_NEAR(leftAt(output, kRampFrames - 1), kCentre, kTolerance);
}

// Acceptance: maxConcurrent 2, StopOldest.
TEST(Mixer, MaxConcurrentStopOldestStopsTheFirstOfThreeAndPlaysTheOtherTwo)
{
    Mixer mixer(desc());
    const auto sound = constant(1.0F, 4096);
    const Play play{.source = resident(sound), .soundId = 7, .maxConcurrent = 2, .onLimit = LimitPolicy::StopOldest};

    for (uint32_t voice = 1; voice <= 3; ++voice)
    {
        Play next = play;
        next.voice = voiceAt(voice);
        sendAll(mixer, {next});
        render(mixer, 64);
    }
    const std::vector<float> output = render(mixer, kRampFrames);

    EXPECT_EQ(receiveAll(mixer), (Events{VoiceEnded{voiceAt(1), EndReason::Stolen}}));
    EXPECT_NEAR(leftAt(output, kRampFrames - 1), 2.0F * kCentre, kTolerance);
}

TEST(Mixer, MaxConcurrentStopQuietestStopsTheQuietestVoiceOfTheSound)
{
    Mixer mixer(desc());
    const auto sound = constant(1.0F, 4096);
    const Play play{.source = resident(sound), .soundId = 7, .maxConcurrent = 2, .onLimit = LimitPolicy::StopQuietest};
    Play loud = play;
    loud.voice = voiceAt(1);
    loud.volume = 0.5F;
    Play quiet = play;
    quiet.voice = voiceAt(2);
    quiet.volume = 0.25F;
    Play third = play;
    third.voice = voiceAt(3);

    sendAll(mixer, {loud, quiet, third});
    render(mixer, 64);

    EXPECT_EQ(receiveAll(mixer), (Events{VoiceEnded{voiceAt(2), EndReason::Stolen}}));
}

TEST(Mixer, MaxConcurrentStopQuietestStopsTheOldestOnATie)
{
    Mixer mixer(desc());
    const auto sound = constant(1.0F, 4096);
    const Play play{.source = resident(sound), .soundId = 7, .volume = 0.5F, .maxConcurrent = 2,
                    .onLimit = LimitPolicy::StopQuietest};
    Play first = play;
    first.voice = voiceAt(1);
    Play second = play;
    second.voice = voiceAt(2);
    Play third = play;
    third.voice = voiceAt(3);

    sendAll(mixer, {first, second, third});
    render(mixer, 64);

    EXPECT_EQ(receiveAll(mixer), (Events{VoiceEnded{voiceAt(1), EndReason::Stolen}}));
}

TEST(Mixer, MaxConcurrentCountsOnlyVoicesOfTheSameSound)
{
    Mixer mixer(desc());
    const auto sound = constant(1.0F, 4096);

    sendAll(mixer, {Play{.voice = voiceAt(1), .source = resident(sound), .soundId = 1, .maxConcurrent = 1},
                    Play{.voice = voiceAt(2), .source = resident(sound), .soundId = 2, .maxConcurrent = 1}});
    const std::vector<float> output = render(mixer, kRampFrames);

    EXPECT_EQ(receiveAll(mixer), Events{});
    EXPECT_NEAR(leftAt(output, kRampFrames - 1), 2.0F * kCentre, kTolerance);
}

TEST(Mixer, MaxConcurrentZeroMeansNoLimit)
{
    Mixer mixer(desc());
    const auto sound = constant(1.0F, 4096);

    sendAll(mixer, {Play{.voice = voiceAt(1), .source = resident(sound), .soundId = 1},
                    Play{.voice = voiceAt(2), .source = resident(sound), .soundId = 1},
                    Play{.voice = voiceAt(3), .source = resident(sound), .soundId = 1}});
    const std::vector<float> output = render(mixer, kRampFrames);

    EXPECT_EQ(receiveAll(mixer), Events{});
    EXPECT_NEAR(leftAt(output, kRampFrames - 1), 3.0F * kCentre, kTolerance);
}

// Acceptance: maxVoices 2, both playing at priority 0.
TEST(Mixer, FullSlotsAHigherPriorityPlayStealsTheQuieterAndALowerPriorityPlayIsDropped)
{
    Mixer mixer(desc(2));
    const auto sound = constant(1.0F, 4096);
    sendAll(mixer, {Play{.voice = voiceAt(1), .source = resident(sound), .volume = 1.0F},
                    Play{.voice = voiceAt(2), .source = resident(sound), .volume = 0.5F}});
    render(mixer, 64);

    sendAll(mixer, {Play{.voice = voiceAt(3), .source = resident(sound), .priority = 1}});
    render(mixer, 64);
    EXPECT_EQ(receiveAll(mixer), (Events{VoiceEnded{voiceAt(2), EndReason::Stolen}}));

    sendAll(mixer, {Play{.voice = voiceAt(4), .source = resident(sound), .priority = -1}});
    render(mixer, 64);
    EXPECT_EQ(receiveAll(mixer), (Events{VoiceEnded{voiceAt(4), EndReason::Dropped}}));
}

TEST(Mixer, FullSlotsStealOnlyVoicesOfEqualOrLowerPriority)
{
    Mixer mixer(desc(2));
    const auto sound = constant(1.0F, 4096);
    sendAll(mixer, {Play{.voice = voiceAt(1), .source = resident(sound), .volume = 0.1F, .priority = 5},
                    Play{.voice = voiceAt(2), .source = resident(sound), .volume = 1.0F, .priority = 0},
                    Play{.voice = voiceAt(3), .source = resident(sound), .priority = 0}});
    render(mixer, 64);

    EXPECT_EQ(receiveAll(mixer), (Events{VoiceEnded{voiceAt(2), EndReason::Stolen}}));
}

TEST(Mixer, FullSlotsStealTheOldestOnATie)
{
    Mixer mixer(desc(2));
    const auto sound = constant(1.0F, 4096);
    sendAll(mixer, {Play{.voice = voiceAt(1), .source = resident(sound), .volume = 0.5F},
                    Play{.voice = voiceAt(2), .source = resident(sound), .volume = 0.5F},
                    Play{.voice = voiceAt(3), .source = resident(sound)}});
    render(mixer, 64);

    EXPECT_EQ(receiveAll(mixer), (Events{VoiceEnded{voiceAt(1), EndReason::Stolen}}));
}

TEST(Mixer, AStoppingVoiceCountsAsSilentWhenChoosingTheQuietest)
{
    Mixer mixer(desc(2));
    const auto sound = constant(1.0F, 4096);
    sendAll(mixer, {Play{.voice = voiceAt(1), .source = resident(sound), .volume = 0.1F},
                    Play{.voice = voiceAt(2), .source = resident(sound), .volume = 1.0F}, Stop{voiceAt(2)},
                    Play{.voice = voiceAt(3), .source = resident(sound)}});
    render(mixer, 64);

    EXPECT_EQ(receiveAll(mixer), (Events{VoiceEnded{voiceAt(2), EndReason::Stolen}}));
}

TEST(Mixer, AStoppingVoiceStillCountsTowardsItsSoundsLimit)
{
    Mixer mixer(desc());
    const auto sound = constant(1.0F, 4096);
    sendAll(mixer, {Play{.voice = voiceAt(1), .source = resident(sound), .soundId = 7}, Stop{voiceAt(1)},
                    Play{.voice = voiceAt(2), .source = resident(sound), .soundId = 7, .maxConcurrent = 1}});
    render(mixer, 64);

    EXPECT_EQ(receiveAll(mixer), (Events{VoiceEnded{voiceAt(2), EndReason::Dropped}}));
}

TEST(Mixer, QuietestComparesVoiceVolumeTimesBusVolume)
{
    Mixer mixer(desc(2));
    const auto sound = constant(1.0F, 4096);
    sendAll(mixer, {SetBusVolume{.bus = 0, .volume = 0.1F},
                    Play{.voice = voiceAt(1), .source = resident(sound), .bus = 0, .volume = 1.0F},
                    Play{.voice = voiceAt(2), .source = resident(sound), .bus = 1, .volume = 0.5F},
                    Play{.voice = voiceAt(3), .source = resident(sound)}});
    render(mixer, 64);

    EXPECT_EQ(receiveAll(mixer), (Events{VoiceEnded{voiceAt(1), EndReason::Stolen}}));
}

TEST(Mixer, AVoiceStolenForTheSoundLimitFreesTheSlotTheNewPlayTakes)
{
    Mixer mixer(desc(2));
    const auto sound = constant(1.0F, 4096);
    sendAll(mixer, {Play{.voice = voiceAt(1), .source = resident(sound), .soundId = 1},
                    Play{.voice = voiceAt(2), .source = resident(sound), .soundId = 2, .volume = 0.1F},
                    Play{.voice = voiceAt(3), .source = resident(sound), .soundId = 1, .maxConcurrent = 1,
                         .onLimit = LimitPolicy::StopOldest}});
    render(mixer, 64);

    EXPECT_EQ(receiveAll(mixer), (Events{VoiceEnded{voiceAt(1), EndReason::Stolen}}));
}

TEST(Mixer, AStolenVoiceEndsAtOnceWithNoRamp)
{
    Mixer mixer(desc(1));
    const auto loud = constant(1.0F, 4096);
    const auto silent = constant(0.0F, 4096);
    sendAll(mixer, {Play{.voice = voiceAt(1), .source = resident(loud)}});
    render(mixer, kRampFrames);

    sendAll(mixer, {Play{.voice = voiceAt(2), .source = resident(silent), .priority = 1}});
    const std::vector<float> output = render(mixer, 64);

    EXPECT_EQ(receiveAll(mixer), (Events{VoiceEnded{voiceAt(1), EndReason::Stolen}}));
    EXPECT_EQ(output, std::vector<float>(128, 0.0F));
}

// Acceptance: SetVolume from 1 to 0 on a constant 1.0 mono source.
TEST(Mixer, SetVolumeFromOneToZeroFallsLinearlyToZeroOverTheRampThenStaysZero)
{
    Mixer mixer(desc());
    const auto sound = constant(1.0F, 4096);
    sendAll(mixer, {Play{.voice = voiceAt(1), .source = resident(sound)}});
    render(mixer, kRampFrames);

    sendAll(mixer, {SetVolume{.voice = voiceAt(1), .volume = 0.0F}});
    const std::vector<float> output = render(mixer, 2 * kRampFrames);

    for (uint32_t i = 0; i < kRampFrames; ++i)
    {
        const float level = 1.0F - static_cast<float>(i + 1) / static_cast<float>(kRampFrames);
        EXPECT_NEAR(leftAt(output, i), level * kCentre, kTolerance) << "frame " << i;
    }
    for (uint32_t i = kRampFrames - 1; i < 2 * kRampFrames; ++i)
    {
        EXPECT_EQ(leftAt(output, i), 0.0F) << "frame " << i;
    }
    EXPECT_EQ(receiveAll(mixer), Events{});
}

// Acceptance: Stop ramps to silence over rampFrames frames, then emits Stopped.
TEST(Mixer, StopRampsToSilenceOverTheRampThenEmitsStopped)
{
    Mixer mixer(desc());
    const auto sound = constant(1.0F, 4096);
    sendAll(mixer, {Play{.voice = voiceAt(1), .source = resident(sound)}});
    render(mixer, kRampFrames);

    sendAll(mixer, {Stop{voiceAt(1)}});
    constexpr uint32_t kBlock = 64;
    for (uint32_t block = 0; block < kRampFrames / kBlock; ++block)
    {
        const std::vector<float> output = render(mixer, kBlock);
        for (uint32_t i = 0; i < kBlock; ++i)
        {
            const uint32_t frame = block * kBlock + i;
            const float level = 1.0F - static_cast<float>(frame + 1) / static_cast<float>(kRampFrames);
            EXPECT_NEAR(leftAt(output, i), level * kCentre, kTolerance) << "frame " << frame;
        }
        const Events expected =
            block + 1 < kRampFrames / kBlock ? Events{} : Events{VoiceEnded{voiceAt(1), EndReason::Stopped}};
        EXPECT_EQ(receiveAll(mixer), expected) << "block " << block;
    }

    EXPECT_EQ(render(mixer, kBlock), std::vector<float>(2 * kBlock, 0.0F));
    EXPECT_EQ(receiveAll(mixer), Events{});
}

TEST(Mixer, PlayAndStopSentBeforeOneRenderBothTakeEffectInIt)
{
    Mixer mixer(desc());
    const auto sound = constant(1.0F, 4096);
    sendAll(mixer, {Play{.voice = voiceAt(1), .source = resident(sound)}, Stop{voiceAt(1)}});

    const std::vector<float> output = render(mixer, kRampFrames);

    EXPECT_EQ(receiveAll(mixer), (Events{VoiceEnded{voiceAt(1), EndReason::Stopped}}));
    EXPECT_EQ(output, std::vector<float>(2 * kRampFrames, 0.0F));
}

TEST(Mixer, SetVolumeOnAStoppingVoiceDoesNotKeepItPlaying)
{
    Mixer mixer(desc());
    const auto sound = constant(1.0F, 4096);
    sendAll(mixer, {Play{.voice = voiceAt(1), .source = resident(sound)}});
    render(mixer, kRampFrames);

    sendAll(mixer, {Stop{voiceAt(1)}, SetVolume{.voice = voiceAt(1), .volume = 1.0F}});
    render(mixer, kRampFrames);

    EXPECT_EQ(receiveAll(mixer), (Events{VoiceEnded{voiceAt(1), EndReason::Stopped}}));
}

// Acceptance: ReleaseBank.
TEST(Mixer, ReleaseBankEndsEveryVoiceOfTheBankThenEmitsBankReleased)
{
    Mixer mixer(desc());
    const auto sound = constant(1.0F, 4096);
    sendAll(mixer, {Play{.voice = voiceAt(1), .source = resident(sound), .bankId = 7},
                    Play{.voice = voiceAt(2), .source = resident(sound), .bankId = 8},
                    Play{.voice = voiceAt(3), .source = resident(sound), .bankId = 7}});
    render(mixer, 64);

    sendAll(mixer, {ReleaseBank{7}});
    const std::vector<float> output = render(mixer, kRampFrames);

    EXPECT_EQ(receiveAll(mixer), (Events{VoiceEnded{voiceAt(1), EndReason::Released},
                                         VoiceEnded{voiceAt(3), EndReason::Released}, BankReleased{7}}));
    // Only the other bank's voice is left.
    EXPECT_NEAR(leftAt(output, kRampFrames - 1), kCentre, kTolerance);
}

TEST(Mixer, ReleaseBankWithNoVoicesEmitsOnlyBankReleased)
{
    Mixer mixer(desc());
    sendAll(mixer, {ReleaseBank{9}});
    render(mixer, 64);

    EXPECT_EQ(receiveAll(mixer), (Events{BankReleased{9}}));
}

TEST(Mixer, AVoiceStoppedThenReleasedEndsOnlyOnce)
{
    Mixer mixer(desc());
    const auto sound = constant(1.0F, 4096);
    sendAll(mixer, {Play{.voice = voiceAt(1), .source = resident(sound), .bankId = 7}});
    render(mixer, kRampFrames);

    sendAll(mixer, {Stop{voiceAt(1)}});
    render(mixer, 64);
    sendAll(mixer, {ReleaseBank{7}});
    render(mixer, 64);
    render(mixer, 2 * kRampFrames);

    EXPECT_EQ(receiveAll(mixer), (Events{VoiceEnded{voiceAt(1), EndReason::Released}, BankReleased{7}}));
}

// Acceptance: two mono voices of constant 0.8 at pan 0.
TEST(Mixer, TwoVoicesSumUnclipped)
{
    Mixer mixer(desc());
    const auto sound = constant(0.8F, 4096);
    sendAll(mixer, {Play{.voice = voiceAt(1), .source = resident(sound)},
                    Play{.voice = voiceAt(2), .source = resident(sound)}});

    render(mixer, kRampFrames);
    const std::vector<float> output = render(mixer, 64);

    for (const float sample : output)
    {
        EXPECT_NEAR(sample, 1.1314F, 1e-4F);
    }
}

// Acceptance: a non-looping mono sound [0, 1] at pitch 0.5.
TEST(Mixer, HalfPitchInterpolatesBetweenFramesThenEnds)
{
    Mixer mixer(desc());
    const std::vector<float> sound{0.0F, 1.0F};
    sendAll(mixer, {Play{.voice = voiceAt(1), .source = resident(sound), .pitch = 0.5F}});

    const std::vector<float> output = render(mixer, 8);

    const std::vector<float> expected{0.0F, 0.5F, 1.0F, 0.5F};
    for (uint32_t i = 0; i < 4; ++i)
    {
        EXPECT_NEAR(leftAt(output, i), expected[i] * startRamp(i) * kCentre, kTolerance) << "frame " << i;
    }
    for (uint32_t i = 4; i < 8; ++i)
    {
        EXPECT_EQ(leftAt(output, i), 0.0F) << "frame " << i;
    }
    EXPECT_EQ(receiveAll(mixer), (Events{VoiceEnded{voiceAt(1), EndReason::Finished}}));
}

// Acceptance: the same sound looping at pitch 0.5.
TEST(Mixer, HalfPitchLoopingInterpolatesFromTheLastFrameIntoTheFirst)
{
    Mixer mixer(desc());
    const std::vector<float> sound{0.0F, 1.0F};
    sendAll(mixer, {Play{.voice = voiceAt(1), .source = resident(sound), .pitch = 0.5F, .looping = true}});

    const std::vector<float> output = render(mixer, 12);

    const std::vector<float> cycle{0.0F, 0.5F, 1.0F, 0.5F};
    for (uint32_t i = 0; i < 12; ++i)
    {
        EXPECT_NEAR(leftAt(output, i), cycle[i % 4] * startRamp(i) * kCentre, kTolerance) << "frame " << i;
    }
    EXPECT_EQ(receiveAll(mixer), Events{});
}

// Acceptance: pitch 2 on a 100-frame resident sound.
TEST(Mixer, DoublePitchEndsAHundredFrameSoundAfterFiftyFrames)
{
    Mixer mixer(desc());
    const auto sound = constant(1.0F, 100);
    sendAll(mixer, {Play{.voice = voiceAt(1), .source = resident(sound), .pitch = 2.0F}});

    const std::vector<float> output = render(mixer, 64);

    for (uint32_t i = 0; i < 50; ++i)
    {
        EXPECT_GT(leftAt(output, i), 0.0F) << "frame " << i;
    }
    for (uint32_t i = 50; i < 64; ++i)
    {
        EXPECT_EQ(leftAt(output, i), 0.0F) << "frame " << i;
    }
    EXPECT_EQ(receiveAll(mixer), (Events{VoiceEnded{voiceAt(1), EndReason::Finished}}));
}

TEST(Mixer, PitchIsClampedToItsRange)
{
    const auto hundred = constant(1.0F, 100);
    Mixer fast(desc());
    sendAll(fast, {Play{.voice = voiceAt(1), .source = resident(hundred), .pitch = 100.0F}});
    const std::vector<float> fastOutput = render(fast, 64);
    // Clamped to kPitchMax 4: 100 frames last 25 output frames.
    EXPECT_GT(leftAt(fastOutput, 24), 0.0F);
    EXPECT_EQ(leftAt(fastOutput, 25), 0.0F);
    EXPECT_EQ(receiveAll(fast), (Events{VoiceEnded{voiceAt(1), EndReason::Finished}}));

    // Clamped to kPitchMin 0.25, by Play and by SetPitch alike: [0, 1] reads in quarter steps.
    const std::vector<float> sound{0.0F, 1.0F};
    const std::vector<float> expected{0.0F, 0.25F, 0.5F, 0.75F, 1.0F, 0.75F, 0.5F, 0.25F};
    for (const bool bySetPitch : {false, true})
    {
        Mixer slow(desc());
        if (bySetPitch)
        {
            sendAll(slow, {Play{.voice = voiceAt(1), .source = resident(sound)},
                           SetPitch{.voice = voiceAt(1), .pitch = 0.01F}});
        }
        else
        {
            sendAll(slow, {Play{.voice = voiceAt(1), .source = resident(sound), .pitch = 0.01F}});
        }
        const std::vector<float> output = render(slow, 12);
        for (uint32_t i = 0; i < 8; ++i)
        {
            EXPECT_NEAR(leftAt(output, i), expected[i] * startRamp(i) * kCentre, kTolerance) << "frame " << i;
        }
        EXPECT_EQ(leftAt(output, 8), 0.0F);
        EXPECT_EQ(receiveAll(slow), (Events{VoiceEnded{voiceAt(1), EndReason::Finished}}));
    }
}

TEST(Mixer, SetPitchChangesTheRateFromTheNextBlock)
{
    Mixer mixer(desc());
    const auto sound = constant(1.0F, 100);
    sendAll(mixer, {Play{.voice = voiceAt(1), .source = resident(sound)}});
    render(mixer, 10);

    sendAll(mixer, {SetPitch{.voice = voiceAt(1), .pitch = 2.0F}});
    const std::vector<float> output = render(mixer, 64);

    // The 90 frames left last 45 output frames at pitch 2.
    EXPECT_GT(leftAt(output, 44), 0.0F);
    EXPECT_EQ(leftAt(output, 45), 0.0F);
    EXPECT_EQ(receiveAll(mixer), (Events{VoiceEnded{voiceAt(1), EndReason::Finished}}));
}

// Acceptance: pan 3 gives the same output as pan 1.
TEST(Mixer, PanBeyondOneIsClampedToOne)
{
    const auto mono = constant(1.0F, 4096);
    const auto stereo = constant(0.5F, 4096, 2);
    for (const ResidentSound sound : {resident(mono), resident(stereo, 2)})
    {
        EXPECT_EQ(steadyOutput(Play{.voice = voiceAt(1), .source = sound, .pan = 3.0F}),
                  steadyOutput(Play{.voice = voiceAt(1), .source = sound, .pan = 1.0F}));
        EXPECT_EQ(steadyOutput(Play{.voice = voiceAt(1), .source = sound, .pan = -3.0F}),
                  steadyOutput(Play{.voice = voiceAt(1), .source = sound, .pan = -1.0F}));
    }
}

TEST(Mixer, MonoSourceIsPannedWithConstantPower)
{
    const auto sound = constant(1.0F, 4096);
    for (const float pan : {-1.0F, -0.5F, 0.0F, 0.5F, 1.0F})
    {
        const auto [left, right] = steadyOutput(Play{.voice = voiceAt(1), .source = resident(sound), .pan = pan});
        const float theta = (pan + 1.0F) * std::numbers::pi_v<float> / 4.0F;
        EXPECT_NEAR(left, std::cos(theta), kTolerance) << "pan " << pan;
        EXPECT_NEAR(right, std::sin(theta), kTolerance) << "pan " << pan;
    }
}

TEST(Mixer, StereoSourceIsBalancedAndKeepsItsChannels)
{
    const std::vector<float> sound = [] {
        std::vector<float> samples;
        for (int frame = 0; frame < 4096; ++frame)
        {
            samples.push_back(0.6F);
            samples.push_back(0.4F);
        }
        return samples;
    }();

    const auto output = [&sound](const float pan) {
        return steadyOutput(Play{.voice = voiceAt(1), .source = resident(sound, 2), .pan = pan});
    };
    const auto [centreLeft, centreRight] = output(0.0F);
    EXPECT_NEAR(centreLeft, 0.6F, kTolerance);
    EXPECT_NEAR(centreRight, 0.4F, kTolerance);
    const auto [leftwardLeft, leftwardRight] = output(-0.5F);
    EXPECT_NEAR(leftwardLeft, 0.6F, kTolerance);
    EXPECT_NEAR(leftwardRight, 0.2F, kTolerance);
    const auto [rightwardLeft, rightwardRight] = output(0.5F);
    EXPECT_NEAR(rightwardLeft, 0.3F, kTolerance);
    EXPECT_NEAR(rightwardRight, 0.4F, kTolerance);
}

TEST(Mixer, SetPanChangesThePan)
{
    Mixer mixer(desc());
    const auto sound = constant(1.0F, 4096);
    sendAll(mixer, {Play{.voice = voiceAt(1), .source = resident(sound)}});
    render(mixer, kRampFrames);

    sendAll(mixer, {SetPan{.voice = voiceAt(1), .pan = -1.0F}});
    const std::vector<float> output = render(mixer, 4);

    EXPECT_NEAR(leftAt(output, 0), 1.0F, kTolerance);
    EXPECT_NEAR(rightAt(output, 0), 0.0F, kTolerance);
}

TEST(Mixer, VoiceGainIsItsVolumeTimesItsBusVolumeTimesTheMasterVolume)
{
    Mixer mixer(desc());
    const auto sound = constant(1.0F, 4096);
    sendAll(mixer, {SetBusVolume{.bus = 1, .volume = 0.5F}, SetMasterVolume{0.5F},
                    Play{.voice = voiceAt(1), .source = resident(sound), .bus = 1, .volume = 0.5F}});

    const std::vector<float> output = render(mixer, kRampFrames + 1);

    EXPECT_NEAR(leftAt(output, kRampFrames), 0.125F * kCentre, kTolerance);
}

TEST(Mixer, BusVolumeRampsLinearlyAndLeavesOtherBuses)
{
    Mixer mixer(desc());
    const auto sound = constant(1.0F, 4096);
    // Bus 0's voice is hard left and bus 1's hard right, so each side shows one bus.
    sendAll(mixer, {Play{.voice = voiceAt(1), .source = resident(sound), .bus = 0, .pan = -1.0F},
                    Play{.voice = voiceAt(2), .source = resident(sound), .bus = 1, .pan = 1.0F}});
    render(mixer, kRampFrames);

    sendAll(mixer, {SetBusVolume{.bus = 0, .volume = 0.0F}});
    const std::vector<float> output = render(mixer, 2 * kRampFrames);

    for (uint32_t i = 0; i < 2 * kRampFrames; ++i)
    {
        const float level = std::max(0.0F, 1.0F - static_cast<float>(i + 1) / static_cast<float>(kRampFrames));
        EXPECT_NEAR(leftAt(output, i), level, kTolerance) << "frame " << i;
        EXPECT_NEAR(rightAt(output, i), 1.0F, kTolerance) << "frame " << i;
    }
}

TEST(Mixer, MasterVolumeRampsLinearly)
{
    Mixer mixer(desc());
    const auto sound = constant(1.0F, 4096);
    sendAll(mixer, {Play{.voice = voiceAt(1), .source = resident(sound)}});
    render(mixer, kRampFrames);

    sendAll(mixer, {SetMasterVolume{0.0F}});
    const std::vector<float> output = render(mixer, 2 * kRampFrames);

    for (uint32_t i = 0; i < 2 * kRampFrames; ++i)
    {
        const float level = std::max(0.0F, 1.0F - static_cast<float>(i + 1) / static_cast<float>(kRampFrames));
        EXPECT_NEAR(leftAt(output, i), level * kCentre, kTolerance) << "frame " << i;
    }
}

// Acceptance: an empty StreamBuffer underruns, plays once refilled, and underruns again later.
TEST(Mixer, EmptyStreamGivesASilentBlockAndCountsOneUnderrunPerRun)
{
    Mixer mixer(desc());
    StreamBuffer buffer(1, 1024);
    sendAll(mixer, {Play{.voice = voiceAt(1), .source = &buffer}});

    EXPECT_EQ(render(mixer, 64), std::vector<float>(128, 0.0F));
    EXPECT_EQ(mixer.underrunCount(), 1U);

    const auto frames = constant(1.0F, 512);
    ASSERT_EQ(buffer.write(frames), 512U);
    const std::vector<float> played = render(mixer, 256);
    EXPECT_GT(leftAt(played, 0), 0.0F);
    EXPECT_GT(leftAt(played, 255), 0.0F);
    render(mixer, 256);
    EXPECT_EQ(mixer.underrunCount(), 1U);

    EXPECT_EQ(render(mixer, 64), std::vector<float>(128, 0.0F));
    EXPECT_EQ(mixer.underrunCount(), 2U);
    // Still the same run of underrunning blocks.
    render(mixer, 64);
    EXPECT_EQ(mixer.underrunCount(), 2U);
    EXPECT_EQ(receiveAll(mixer), Events{});
}

TEST(Mixer, StreamThatRunsOutMidBlockIsSilentForTheRestAndKeepsItsPlace)
{
    Mixer mixer(desc());
    StreamBuffer buffer(1, 1024);
    sendAll(mixer, {Play{.voice = voiceAt(1), .source = &buffer}});
    // Play through the start ramp first, so later frames are at gain 1.
    ASSERT_EQ(buffer.write(constant(0.0F, kRampFrames)), kRampFrames);
    render(mixer, kRampFrames);
    EXPECT_EQ(mixer.underrunCount(), 0U);

    ASSERT_EQ(buffer.write(std::vector<float>{0.1F, 0.2F, 0.3F}), 3U);
    const std::vector<float> first = render(mixer, 64);
    EXPECT_NEAR(leftAt(first, 0), 0.1F * kCentre, kTolerance);
    EXPECT_NEAR(leftAt(first, 1), 0.2F * kCentre, kTolerance);
    EXPECT_NEAR(leftAt(first, 2), 0.3F * kCentre, kTolerance);
    for (uint32_t i = 3; i < 64; ++i)
    {
        EXPECT_EQ(leftAt(first, i), 0.0F) << "frame " << i;
    }
    EXPECT_EQ(mixer.underrunCount(), 1U);

    ASSERT_EQ(buffer.write(std::vector<float>{0.4F, 0.5F}), 2U);
    const std::vector<float> second = render(mixer, 64);
    EXPECT_NEAR(leftAt(second, 0), 0.4F * kCentre, kTolerance);
    EXPECT_NEAR(leftAt(second, 1), 0.5F * kCentre, kTolerance);
    EXPECT_EQ(leftAt(second, 2), 0.0F);
    EXPECT_EQ(mixer.underrunCount(), 1U);

    ASSERT_EQ(buffer.write(constant(1.0F, 64)), 64U);
    render(mixer, 64);
    EXPECT_EQ(mixer.underrunCount(), 1U);
    render(mixer, 64);
    EXPECT_EQ(mixer.underrunCount(), 2U);
}

TEST(Mixer, StreamWaitsForTheFrameItInterpolatesTowards)
{
    Mixer mixer(desc());
    StreamBuffer buffer(1, 16);
    sendAll(mixer, {Play{.voice = voiceAt(1), .source = &buffer, .pitch = 0.5F}});

    // Positions 0, 0.5 and 1 need frames 0 and 1; position 1.5 needs frame 2, which isn't there yet.
    ASSERT_EQ(buffer.write(std::vector<float>{0.0F, 1.0F}), 2U);
    const std::vector<float> first = render(mixer, 64);
    EXPECT_NEAR(leftAt(first, 0), 0.0F, kTolerance);
    EXPECT_NEAR(leftAt(first, 1), 0.5F * startRamp(1) * kCentre, kTolerance);
    EXPECT_NEAR(leftAt(first, 2), 1.0F * startRamp(2) * kCentre, kTolerance);
    EXPECT_EQ(leftAt(first, 3), 0.0F);
    EXPECT_EQ(mixer.underrunCount(), 1U);

    // Position 1.5 resumes; past the end of an ended stream, frames read 0.
    ASSERT_EQ(buffer.write(std::vector<float>{0.0F}), 1U);
    buffer.markEnded();
    const std::vector<float> second = render(mixer, 64);
    EXPECT_NEAR(leftAt(second, 0), 0.5F * startRamp(64) * kCentre, kTolerance);
    EXPECT_NEAR(leftAt(second, 1), 0.0F, kTolerance);
    EXPECT_EQ(receiveAll(mixer), (Events{VoiceEnded{voiceAt(1), EndReason::Finished}}));
}

TEST(Mixer, StreamMarkedEndedFinishesOnceDrained)
{
    Mixer mixer(desc());
    StreamBuffer buffer(1, 64);
    sendAll(mixer, {Play{.voice = voiceAt(1), .source = &buffer}});
    ASSERT_EQ(buffer.write(constant(1.0F, 10)), 10U);
    buffer.markEnded();

    const std::vector<float> output = render(mixer, 64);

    EXPECT_GT(leftAt(output, 9), 0.0F);
    EXPECT_EQ(leftAt(output, 10), 0.0F);
    EXPECT_EQ(receiveAll(mixer), (Events{VoiceEnded{voiceAt(1), EndReason::Finished}}));
    EXPECT_EQ(mixer.underrunCount(), 0U);
}

TEST(Mixer, StreamAtHalfPitchInterpolatesLikeAResidentSound)
{
    Mixer mixer(desc());
    StreamBuffer buffer(1, 16);
    ASSERT_EQ(buffer.write(std::vector<float>{0.0F, 1.0F}), 2U);
    buffer.markEnded();
    sendAll(mixer, {Play{.voice = voiceAt(1), .source = &buffer, .pitch = 0.5F}});

    const std::vector<float> output = render(mixer, 8);

    const std::vector<float> expected{0.0F, 0.5F, 1.0F, 0.5F, 0.0F, 0.0F, 0.0F, 0.0F};
    for (uint32_t i = 0; i < 8; ++i)
    {
        EXPECT_NEAR(leftAt(output, i), expected[i] * startRamp(i) * kCentre, kTolerance) << "frame " << i;
    }
    EXPECT_EQ(receiveAll(mixer), (Events{VoiceEnded{voiceAt(1), EndReason::Finished}}));
}

TEST(Mixer, StreamAtDoublePitchSkipsEveryOtherFrame)
{
    Mixer mixer(desc());
    StreamBuffer buffer(2, 16);
    std::vector<float> frames;
    for (int frame = 0; frame < 10; ++frame)
    {
        frames.push_back(static_cast<float>(frame) / 10.0F);
        frames.push_back(-static_cast<float>(frame) / 10.0F);
    }
    ASSERT_EQ(buffer.write(frames), 10U);
    buffer.markEnded();
    sendAll(mixer, {Play{.voice = voiceAt(1), .source = &buffer, .pitch = 2.0F}});

    const std::vector<float> output = render(mixer, 8);

    for (uint32_t i = 0; i < 5; ++i)
    {
        const float value = static_cast<float>(2 * i) / 10.0F;
        EXPECT_NEAR(leftAt(output, i), value * startRamp(i), kTolerance) << "frame " << i;
        EXPECT_NEAR(rightAt(output, i), -value * startRamp(i), kTolerance) << "frame " << i;
    }
    EXPECT_EQ(leftAt(output, 5), 0.0F);
    EXPECT_EQ(receiveAll(mixer), (Events{VoiceEnded{voiceAt(1), EndReason::Finished}}));
}

TEST(Mixer, ControlsNamingAVoiceTheMixerDoesNotHoldAreIgnored)
{
    Mixer mixer(desc());
    const auto sound = constant(1.0F, 4096);
    sendAll(mixer, {Play{.voice = voiceAt(1), .source = resident(sound)}});
    render(mixer, kRampFrames);

    for (const Handle<Voice> unknown : {voiceAt(9), Handle<Voice>{}})
    {
        sendAll(mixer, {Stop{unknown}, SetVolume{.voice = unknown, .volume = 0.0F},
                        SetPitch{.voice = unknown, .pitch = 2.0F}, SetPan{.voice = unknown, .pan = 1.0F},
                        SetPosition{.voice = unknown, .position = Vec3{50.0F, 0.0F, 0.0F}}});
    }
    const std::vector<float> output = render(mixer, 2 * kRampFrames);

    for (const float sample : output)
    {
        EXPECT_NEAR(sample, kCentre, kTolerance);
    }
    EXPECT_EQ(receiveAll(mixer), Events{});
}

TEST(Mixer, SendReturnsFalseWhenTheCommandQueueIsFullAndDoesNotQueueTheCommand)
{
    Mixer mixer(MixerDesc{.busCount = 1, .maxVoices = 8, .queueCapacity = 2});
    const auto sound = constant(1.0F, 4096);

    EXPECT_TRUE(mixer.send(Play{.voice = voiceAt(1), .source = resident(sound)}));
    EXPECT_TRUE(mixer.send(Play{.voice = voiceAt(2), .source = resident(sound)}));
    EXPECT_FALSE(mixer.send(Play{.voice = voiceAt(3), .source = resident(sound)}));
    render(mixer, 64);

    sendAll(mixer, {Stop{voiceAt(1)}, Stop{voiceAt(2)}});
    render(mixer, 64);
    sendAll(mixer, {Stop{voiceAt(3)}});
    render(mixer, kRampFrames);

    EXPECT_EQ(receiveAll(mixer), (Events{VoiceEnded{voiceAt(1), EndReason::Stopped},
                                         VoiceEnded{voiceAt(2), EndReason::Stopped}}));
}

TEST(Mixer, ReceiveReturnsFalseWhenNoEventIsPending)
{
    Mixer mixer(desc());
    render(mixer, 64);

    MixerEvent event;
    EXPECT_FALSE(mixer.receive(event));
}

TEST(Mixer, EventQueueHoldsTwiceMaxVoicesPlusQueueCapacityEvents)
{
    Mixer mixer(MixerDesc{.busCount = 1, .maxVoices = 2, .queueCapacity = 2});
    const std::vector<float> oneFrame{1.0F};

    sendAll(mixer, {Play{.voice = voiceAt(1), .source = resident(oneFrame)},
                    Play{.voice = voiceAt(2), .source = resident(oneFrame)}});
    render(mixer, 64);
    sendAll(mixer, {Play{.voice = voiceAt(3), .source = resident(oneFrame)},
                    Play{.voice = voiceAt(4), .source = resident(oneFrame)}});
    render(mixer, 64);
    sendAll(mixer, {ReleaseBank{1}, ReleaseBank{2}});
    render(mixer, 64);

    EXPECT_EQ(receiveAll(mixer), (Events{VoiceEnded{voiceAt(1), EndReason::Finished},
                                         VoiceEnded{voiceAt(2), EndReason::Finished},
                                         VoiceEnded{voiceAt(3), EndReason::Finished},
                                         VoiceEnded{voiceAt(4), EndReason::Finished}, BankReleased{1},
                                         BankReleased{2}}));
}

TEST(Mixer, RenderOverwritesTheOutput)
{
    Mixer mixer(desc());
    std::vector<float> output(128, 9.0F);

    mixer.render(output);

    EXPECT_EQ(output, std::vector<float>(128, 0.0F));
}

TEST(Mixer, QueuedCommandsApplyInTheOrderSent)
{
    Mixer mixer(desc());
    const auto sound = constant(1.0F, 4096);
    sendAll(mixer, {Play{.voice = voiceAt(1), .source = resident(sound)},
                    SetVolume{.voice = voiceAt(1), .volume = 0.5F}, SetVolume{.voice = voiceAt(1), .volume = 0.25F}});

    const std::vector<float> output = render(mixer, kRampFrames + 1);

    EXPECT_NEAR(leftAt(output, kRampFrames), 0.25F * kCentre, kTolerance);
}

namespace
{
    constexpr uint32_t kBlock = 64;

    // Renders past the volume ramp and one block with nothing changing, then returns the next block.
    std::vector<float> settledBlock(Mixer &mixer)
    {
        render(mixer, kRampFrames);
        render(mixer, kBlock);
        return render(mixer, kBlock);
    }

    Play spatialPlay(const std::vector<float> &sound, const Vec3 position)
    {
        return Play{.voice = voiceAt(1), .source = resident(sound), .spatial = true, .position = position};
    }

    void expectAllFrames(const std::vector<float> &output, const float left, const float right)
    {
        for (uint32_t i = 0; i < kBlock; ++i)
        {
            EXPECT_NEAR(leftAt(output, i), left, kTolerance) << "frame " << i;
            EXPECT_NEAR(rightAt(output, i), right, kTolerance) << "frame " << i;
        }
    }
} // namespace

// Acceptance: spatial within minDistance has distance gain 1; at d = 0.5 the pan is 0.
TEST(MixerSpatial, VoiceInsideMinDistanceIsAtFullDistanceGain)
{
    Mixer mixer(desc());
    const auto sound = constant(1.0F, 8192);
    sendAll(mixer, {spatialPlay(sound, Vec3{0.0F, 0.0F, -0.5F})});

    expectAllFrames(settledBlock(mixer), kCentre, kCentre);
}

TEST(MixerSpatial, VoiceBeyondMinDistanceFallsOffAsMinOverDistance)
{
    Mixer mixer(desc());
    const auto sound = constant(1.0F, 8192);
    sendAll(mixer, {spatialPlay(sound, Vec3{0.0F, 0.0F, -4.0F})});

    expectAllFrames(settledBlock(mixer), 0.25F * kCentre, 0.25F * kCentre);
}

TEST(MixerSpatial, VoiceAtMaxDistanceIsSilent)
{
    Mixer mixer(desc());
    const auto sound = constant(1.0F, 8192);
    sendAll(mixer, {spatialPlay(sound, Vec3{0.0F, 0.0F, -50.0F})});

    expectAllFrames(settledBlock(mixer), 0.0F, 0.0F);
}

TEST(MixerSpatial, VoiceToTheRightOfTheDefaultListenerPansFullyRightWithDistanceGain)
{
    Mixer mixer(desc());
    const auto sound = constant(1.0F, 8192);
    sendAll(mixer, {spatialPlay(sound, Vec3{3.0F, 0.0F, 0.0F})});

    expectAllFrames(settledBlock(mixer), 0.0F, 1.0F / 3.0F);
}

TEST(MixerSpatial, ListenerForwardChangeMovesTheRightAxisToEveryVoice)
{
    Mixer mixer(desc());
    const auto sound = constant(1.0F, 8192);
    sendAll(mixer, {spatialPlay(sound, Vec3{3.0F, 0.0F, 0.0F}),
                    SetListener{Listener{.forward = Vec3{1.0F, 0.0F, 0.0F}, .up = Vec3{0.0F, 1.0F, 0.0F}}}});

    // Right is (0, 0, 1), so a voice on +X is straight ahead.
    expectAllFrames(settledBlock(mixer), kCentre / 3.0F, kCentre / 3.0F);
}

TEST(MixerSpatial, ListenerForwardIsNormalised)
{
    Mixer mixer(desc());
    const auto sound = constant(1.0F, 8192);
    // Unnormalised, the right axis would be (15, 0, 0) and the pan clamped to 1; normalised it is
    // (1, 0, 0), distance 0.5 gives gain 1 and pan 0.3 / 0.5 = 0.6.
    sendAll(mixer, {spatialPlay(sound, Vec3{0.3F, 0.0F, -0.4F}),
                    SetListener{Listener{.forward = Vec3{0.0F, 0.0F, -5.0F}, .up = Vec3{0.0F, 3.0F, 0.0F}}}});

    const float theta = 1.6F * std::numbers::pi_v<float> / 4.0F;
    expectAllFrames(settledBlock(mixer), std::cos(theta), std::sin(theta));
}

TEST(MixerSpatial, VoiceAtTheListenersPositionIsCentredAtFullGain)
{
    Mixer mixer(desc());
    const auto sound = constant(1.0F, 8192);
    sendAll(mixer, {spatialPlay(sound, Vec3{7.0F, 2.0F, 3.0F}), SetListener{Listener{.position = Vec3{7.0F, 2.0F, 3.0F}}}});

    expectAllFrames(settledBlock(mixer), kCentre, kCentre);
}

TEST(MixerSpatial, ListenerPositionIsTheOriginOfDistanceAndDirection)
{
    Mixer mixer(desc());
    const auto sound = constant(1.0F, 8192);
    sendAll(mixer, {spatialPlay(sound, Vec3{13.0F, 0.0F, 0.0F}), SetListener{Listener{.position = Vec3{10.0F, 0.0F, 0.0F}}}});

    expectAllFrames(settledBlock(mixer), 0.0F, 1.0F / 3.0F);
}

TEST(MixerSpatial, ListenerChangeReachesAVoiceThatDidNotMove)
{
    Mixer mixer(desc());
    const auto sound = constant(1.0F, 8192);
    sendAll(mixer, {spatialPlay(sound, Vec3{0.0F, 0.0F, -4.0F})});
    static_cast<void>(settledBlock(mixer));

    sendAll(mixer, {SetListener{Listener{.position = Vec3{0.0F, 0.0F, -2.0F}}}});
    render(mixer, kBlock); // the block the change moves across
    expectAllFrames(render(mixer, kBlock), 0.5F * kCentre, 0.5F * kCentre);
}

TEST(MixerSpatial, SetPositionMovesGainLinearlyAcrossTheNextBlockThenHolds)
{
    Mixer mixer(desc());
    const auto sound = constant(1.0F, 8192);
    sendAll(mixer, {spatialPlay(sound, Vec3{0.0F, 0.0F, -1.0F})});
    static_cast<void>(settledBlock(mixer));

    sendAll(mixer, {SetPosition{.voice = voiceAt(1), .position = Vec3{0.0F, 0.0F, -2.0F}}});
    const std::vector<float> moving = render(mixer, kBlock);
    for (uint32_t i = 0; i < kBlock; ++i)
    {
        const float expected = kCentre * (1.0F - 0.5F * static_cast<float>(i + 1) / static_cast<float>(kBlock));
        EXPECT_NEAR(leftAt(moving, i), expected, kTolerance) << "frame " << i;
        EXPECT_NEAR(rightAt(moving, i), expected, kTolerance) << "frame " << i;
    }
    expectAllFrames(render(mixer, kBlock), 0.5F * kCentre, 0.5F * kCentre);
}

TEST(MixerSpatial, PanMovesLinearlyAcrossTheBlockFromThePanValue)
{
    Mixer mixer(desc());
    const auto sound = constant(1.0F, 8192);
    sendAll(mixer, {spatialPlay(sound, Vec3{0.0F, 0.0F, -1.0F})});
    static_cast<void>(settledBlock(mixer));

    // Within minDistance the gain stays 1, so only the pan moves, from 0 to 1.
    sendAll(mixer, {SetPosition{.voice = voiceAt(1), .position = Vec3{1.0F, 0.0F, 0.0F}}});
    const std::vector<float> moving = render(mixer, kBlock);
    for (uint32_t i = 0; i < kBlock; ++i)
    {
        const float theta = (static_cast<float>(i + 1) / static_cast<float>(kBlock) + 1.0F) *
                            std::numbers::pi_v<float> / 4.0F;
        EXPECT_NEAR(leftAt(moving, i), std::cos(theta), kTolerance) << "frame " << i;
        EXPECT_NEAR(rightAt(moving, i), std::sin(theta), kTolerance) << "frame " << i;
    }
}

namespace
{
    void expectSilentAndFinite(const std::vector<float> &output)
    {
        for (size_t i = 0; i < output.size(); ++i)
        {
            ASSERT_TRUE(std::isfinite(output[i])) << "sample " << i;
            EXPECT_EQ(output[i], 0.0F) << "sample " << i;
        }
    }
} // namespace

TEST(MixerSpatial, VoiceWhoseSquaredOffsetOverflowsAFloatIsSilentAndFinite)
{
    Mixer mixer(desc());
    const auto sound = constant(1.0F, 8192);
    sendAll(mixer, {spatialPlay(sound, Vec3{1e20F, 0.0F, 0.0F})});

    expectSilentAndFinite(render(mixer, kRampFrames + kBlock));
}

TEST(MixerSpatial, VoiceWhoseOffsetOverflowsAFloatIsSilentAndFinite)
{
    Mixer mixer(desc());
    const auto sound = constant(1.0F, 8192);
    sendAll(mixer, {spatialPlay(sound, Vec3{3e38F, 0.0F, 0.0F}), SetListener{Listener{.position = Vec3{-3e38F, 0.0F, 0.0F}}}});

    expectSilentAndFinite(render(mixer, kRampFrames + kBlock));
}

TEST(MixerSpatial, VoiceMovedBeyondFloatDistanceFadesOutHoldingItsPan)
{
    Mixer mixer(desc());
    const auto sound = constant(1.0F, 8192);
    sendAll(mixer, {Play{.voice = voiceAt(1), .source = resident(sound), .spatial = true, .position = Vec3{3.0F, 0.0F, 0.0F}}});
    static_cast<void>(settledBlock(mixer));

    sendAll(mixer, {SetPosition{.voice = voiceAt(1), .position = Vec3{1e20F, 0.0F, 0.0F}}});
    const std::vector<float> moving = render(mixer, kBlock);
    for (uint32_t i = 0; i < kBlock; ++i)
    {
        const float expected = (1.0F / 3.0F) * (1.0F - static_cast<float>(i + 1) / static_cast<float>(kBlock));
        ASSERT_TRUE(std::isfinite(leftAt(moving, i)) && std::isfinite(rightAt(moving, i))) << "frame " << i;
        EXPECT_NEAR(leftAt(moving, i), 0.0F, kTolerance) << "frame " << i;
        EXPECT_NEAR(rightAt(moving, i), expected, kTolerance) << "frame " << i;
    }
    expectSilentAndFinite(render(mixer, kBlock));
}

TEST(MixerSpatial, FirstBlockStartsAtTheValuesComputedAfterTheBlocksCommands)
{
    Mixer mixer(desc());
    const auto sound = constant(1.0F, 8192);
    // Played at distance 1 (gain 1), moved to distance 4 (gain 0.25) in the same block: the block
    // has no slope from 1, it is at 0.25 from its first frame.
    sendAll(mixer, {spatialPlay(sound, Vec3{0.0F, 0.0F, -1.0F}),
                    SetPosition{.voice = voiceAt(1), .position = Vec3{0.0F, 0.0F, -4.0F}}});

    const std::vector<float> output = render(mixer, kBlock);

    for (uint32_t i = 0; i < kBlock; ++i)
    {
        EXPECT_NEAR(leftAt(output, i), 0.25F * startRamp(i) * kCentre, kTolerance) << "frame " << i;
        EXPECT_NEAR(rightAt(output, i), 0.25F * startRamp(i) * kCentre, kTolerance) << "frame " << i;
    }
}

TEST(MixerSpatial, SetPanOnASpatialVoiceChangesNothing)
{
    Mixer mixer(desc());
    const auto sound = constant(1.0F, 8192);
    sendAll(mixer, {spatialPlay(sound, Vec3{0.0F, 0.0F, -0.5F}), SetPan{.voice = voiceAt(1), .pan = 1.0F}});

    expectAllFrames(settledBlock(mixer), kCentre, kCentre);
}

TEST(MixerSpatial, SetPositionOnANonSpatialVoiceChangesNothing)
{
    Mixer mixer(desc());
    const auto sound = constant(1.0F, 8192);
    sendAll(mixer, {Play{.voice = voiceAt(1), .source = resident(sound)},
                    SetPosition{.voice = voiceAt(1), .position = Vec3{50.0F, 0.0F, 0.0F}}});

    expectAllFrames(settledBlock(mixer), kCentre, kCentre);
}

TEST(MixerSpatial, NonSpatialVoiceIgnoresTheListener)
{
    Mixer mixer(desc());
    const auto sound = constant(1.0F, 8192);
    sendAll(mixer, {Play{.voice = voiceAt(1), .source = resident(sound)},
                    SetListener{Listener{.position = Vec3{100.0F, 0.0F, 0.0F}}}});

    expectAllFrames(settledBlock(mixer), kCentre, kCentre);
}

TEST(MixerSpatial, StereoSourceIsBalancedByTheSpatialPan)
{
    Mixer mixer(desc());
    const auto sound = constant(1.0F, 8192, 2);
    sendAll(mixer, {Play{.voice = voiceAt(1),
                         .source = resident(sound, 2),
                         .spatial = true,
                         .position = Vec3{-0.6F, 0.0F, -0.8F}}});

    // At distance 1 the pan is -0.6, which scales R by 0.4.
    expectAllFrames(settledBlock(mixer), 1.0F, 0.4F);
}

TEST(MixerSpatial, StoppingSpatialVoiceStillFollowsSetPosition)
{
    Mixer mixer(desc());
    const auto sound = constant(1.0F, 8192);
    sendAll(mixer, {spatialPlay(sound, Vec3{0.0F, 0.0F, -0.5F})});
    static_cast<void>(settledBlock(mixer));

    // Stop takes kRampFrames to silence; moving it at the same time changes the pan it ramps out with.
    sendAll(mixer, {Stop{.voice = voiceAt(1)}, SetPosition{.voice = voiceAt(1), .position = Vec3{1.0F, 0.0F, 0.0F}}});
    const std::vector<float> output = render(mixer, kBlock);

    EXPECT_LT(leftAt(output, kBlock - 1), rightAt(output, kBlock - 1));
}

TEST(MixerSpatial, FarSpatialVoiceIsStolenBeforeANearOneAtTheSamePriority)
{
    Mixer mixer(desc(2));
    const auto sound = constant(1.0F, 8192);
    sendAll(mixer, {Play{.voice = voiceAt(1), .source = resident(sound), .spatial = true, .position = Vec3{0.0F, 0.0F, -2.0F}},
                    Play{.voice = voiceAt(2), .source = resident(sound), .spatial = true, .position = Vec3{0.0F, 0.0F, -8.0F}}});
    render(mixer, kBlock);
    static_cast<void>(receiveAll(mixer));

    sendAll(mixer, {Play{.voice = voiceAt(3), .source = resident(sound)}});
    render(mixer, kBlock);

    EXPECT_EQ(receiveAll(mixer), (Events{VoiceEnded{voiceAt(2), EndReason::Stolen}}));
}

TEST(MixerSpatial, VoiceStartingInTheSameBlockHasItsDistanceGainWhenStealing)
{
    Mixer mixer(desc(2));
    const auto sound = constant(1.0F, 8192);
    // Voice 1 is near and voice 2 far, both starting this block; the oldest wins a tie, so only the
    // distance gain makes the third play steal voice 2.
    sendAll(mixer, {Play{.voice = voiceAt(1), .source = resident(sound), .spatial = true, .position = Vec3{0.0F, 0.0F, -2.0F}},
                    Play{.voice = voiceAt(2), .source = resident(sound), .spatial = true, .position = Vec3{0.0F, 0.0F, -8.0F}},
                    Play{.voice = voiceAt(3), .source = resident(sound)}});
    render(mixer, kBlock);

    EXPECT_EQ(receiveAll(mixer), (Events{VoiceEnded{voiceAt(2), EndReason::Stolen}}));
}

TEST(MixerSpatial, ListenerAndVec3CompareByValue)
{
    EXPECT_EQ((Vec3{1.0F, 2.0F, 3.0F}), (Vec3{1.0F, 2.0F, 3.0F}));
    EXPECT_FALSE((Vec3{1.0F, 2.0F, 3.0F}) == (Vec3{1.0F, 2.0F, 4.0F}));
    EXPECT_EQ(Listener{}.forward, (Vec3{0.0F, 0.0F, -1.0F}));
    EXPECT_EQ(Listener{}.up, (Vec3{0.0F, 1.0F, 0.0F}));
    EXPECT_EQ(Listener{}, Listener{});
}
