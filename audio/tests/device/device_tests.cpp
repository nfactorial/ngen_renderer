// Spec: audio-device. Behaviour changes go through it.
#include "device/device_impl.h"

#include "common/test_sound_data.h"
#include "common/wait_until.h"
#include "device/fake_backend.h"
#include "mixer/gain_ramp.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <functional>
#include <limits>
#include <memory>
#include <span>
#include <string>
#include <thread>
#include <vector>

using namespace ngen::audio;
using namespace std::chrono_literals;
using ngen::ErrorCode;
using ngen::Handle;
using ngen::audio::test::FakeBackend;
using ngen::audio::test::waitUntil;

namespace
{
    constexpr uint32_t kBlockFrames = 480;
    // test::oggSine() decoded: 0.2 s at 48 kHz.
    constexpr uint32_t kSineFrames = 9600;
    // The sine's peak is about 0.125; a block of it is well above this.
    constexpr float kAudible = 0.05F;
    constexpr float kNaN = std::numeric_limits<float>::quiet_NaN();
    constexpr float kInfinity = std::numeric_limits<float>::infinity();

    constexpr BusId kMusic{0};
    constexpr BusId kSfx{1};

    // The largest magnitude on one channel (0 left, 1 right) of a stereo block.
    float peak(const std::span<const float> block, const size_t channel)
    {
        float result = 0.0F;
        for (size_t i = channel; i < block.size(); i += 2)
        {
            result = std::max(result, std::abs(block[i]));
        }
        return result;
    }

    float peak(const std::span<const float> block)
    {
        return std::max(peak(block, 0), peak(block, 1));
    }

    BankEntry sineEntry(const BusId bus = kMusic, const bool streamed = false)
    {
        return BankEntry{.source = test::oggSine(), .format = SoundFormat::OggVorbis, .streamed = streamed, .bus = bus};
    }

    struct Message
    {
        Severity severity = Severity::Warning;
        std::string text;
    };

    class AudioDeviceTest : public ::testing::Test
    {
    protected:
        static AudioDeviceDesc desc(const uint32_t maxVoices = 8, const size_t memoryBudget = size_t{1} << 24)
        {
            return AudioDeviceDesc{.buses = {"music", "sfx"}, .maxVoices = maxVoices, .memoryBudget = memoryBudget};
        }

        void makeDevice(AudioDeviceDesc description)
        {
            description.messageSink = [this](const Severity severity, const std::string_view text)
            { messages_.push_back(Message{severity, std::string(text)}); };
            auto backend = std::make_unique<FakeBackend>();
            backend_ = backend.get();
            auto created = DeviceImpl::create(description, std::move(backend));
            ASSERT_TRUE(created.has_value()) << created.error().message;
            device_ = std::move(*created);
        }

        // Calls update() about once a millisecond until `condition` holds; false if it never does.
        bool updateUntil(const std::function<bool()> &condition)
        {
            return waitUntil(
                [&]
                {
                    device_->update();
                    return condition();
                });
        }

        // Loads `entries` and updates until the load has finished, loaded or failed.
        BankLoad loadAndWait(const std::vector<BankEntry> &entries)
        {
            const auto loaded = device_->loadBank(entries);
            EXPECT_TRUE(loaded.has_value());
            if (!loaded)
            {
                return {};
            }
            EXPECT_TRUE(updateUntil(
                [&]
                {
                    const auto state = device_->bankState(loaded->bank);
                    return !state || *state != BankState::Loading;
                }));
            return *loaded;
        }

        // Loads a bank of the sine on the music bus, resident, and expects it Ready.
        Handle<Sound> readySine(const bool streamed = false)
        {
            const BankLoad loaded = loadAndWait({sineEntry(kMusic, streamed)});
            EXPECT_EQ(device_->bankState(loaded.bank), BankState::Ready);
            return loaded.sounds.empty() ? Handle<Sound>{} : loaded.sounds[0];
        }

        [[nodiscard]] size_t count(const Severity severity) const
        {
            return static_cast<size_t>(std::ranges::count_if(
                messages_, [severity](const Message &message) { return message.severity == severity; }));
        }

        // Declared first, so the device that reports into it goes before it.
        std::vector<Message> messages_;
        FakeBackend *backend_ = nullptr; // owned by device_
        std::unique_ptr<DeviceImpl> device_;
    };

    ngen::Error createError(const AudioDeviceDesc &description)
    {
        auto created = DeviceImpl::create(description, std::make_unique<FakeBackend>());
        EXPECT_FALSE(created.has_value());
        return created ? ngen::makeError(ErrorCode::Internal, "created") : created.error();
    }
} // namespace

TEST(AudioDeviceCreate, RejectsNoBusesNoVoicesAndNoMemoryBudget)
{
    EXPECT_EQ(createError(AudioDeviceDesc{}).code, ErrorCode::InvalidArgument);
    EXPECT_EQ(createError(AudioDeviceDesc{.buses = {"sfx"}, .maxVoices = 0}).code, ErrorCode::InvalidArgument);
    EXPECT_EQ(createError(AudioDeviceDesc{.buses = {"sfx"}, .memoryBudget = 0}).code, ErrorCode::InvalidArgument);
}

TEST(AudioDeviceCreate, ReturnsTheBackendsStartFailureAsItIs)
{
    auto backend = std::make_unique<FakeBackend>();
    backend->failStarts(ngen::makeError(ErrorCode::Internal, "ma_device_start failed: no device (-200)"));

    const auto created = DeviceImpl::create(AudioDeviceDesc{.buses = {"sfx"}}, std::move(backend));

    ASSERT_FALSE(created.has_value());
    EXPECT_EQ(created.error().code, ErrorCode::Internal);
    EXPECT_EQ(created.error().message, "ma_device_start failed: no device (-200)");
}

TEST_F(AudioDeviceTest, LoadBank_RejectsABusOutsideTheDevicesNamingTheEntry)
{
    makeDevice(desc());

    const auto loaded = device_->loadBank(std::vector<BankEntry>{sineEntry(kSfx), sineEntry(BusId{2})});

    ASSERT_FALSE(loaded.has_value());
    EXPECT_EQ(loaded.error().code, ErrorCode::InvalidArgument);
    EXPECT_NE(loaded.error().message.find("entry 1"), std::string::npos) << loaded.error().message;
}

TEST_F(AudioDeviceTest, Play_AReadyResidentSoundSoundsAndEndsOnceItsFramesAreUsedUp)
{
    makeDevice(desc());
    const Handle<Sound> sound = readySine();

    const Handle<Voice> voice = device_->play(sound);
    ASSERT_FALSE(voice.isNull());
    EXPECT_GT(peak(backend_->pull(kBlockFrames)), kAudible);
    EXPECT_GT(peak(backend_->pull(kBlockFrames)), kAudible);

    (void)backend_->pull(kSineFrames); // well past its last frame
    // The handle stays live until update() takes the voice's end.
    EXPECT_TRUE(device_->isPlaying(voice));
    device_->update();
    EXPECT_FALSE(device_->isPlaying(voice));
    EXPECT_TRUE(messages_.empty());
}

TEST_F(AudioDeviceTest, Play_OfASoundInALoadingBankReturnsNullAndReportsOneWarning)
{
    makeDevice(desc());
    // A load becomes Ready only in an update(), so with none since, it is still Loading.
    const auto loaded = device_->loadBank(std::vector<BankEntry>{sineEntry()});
    ASSERT_TRUE(loaded.has_value());
    ASSERT_EQ(device_->bankState(loaded->bank), BankState::Loading);

    const Handle<Voice> voice = device_->play(loaded->sounds[0]);

    EXPECT_TRUE(voice.isNull());
    ASSERT_EQ(messages_.size(), 1U);
    EXPECT_EQ(messages_[0].severity, Severity::Warning);
}

TEST_F(AudioDeviceTest, Play_OfANullSoundReturnsNullAndReportsOneWarning)
{
    makeDevice(desc());

    EXPECT_TRUE(device_->play(Handle<Sound>{}).isNull());

    ASSERT_EQ(messages_.size(), 1U);
    EXPECT_EQ(messages_[0].severity, Severity::Warning);
}

TEST_F(AudioDeviceTest, Play_ThreeOnTwoVoicesStealsOneAndUpdateFreesItsHandle)
{
    makeDevice(desc(2));
    const Handle<Sound> sound = readySine();

    const Handle<Voice> first = device_->play(sound);
    const Handle<Voice> second = device_->play(sound);
    const Handle<Voice> third = device_->play(sound);
    (void)backend_->pull(kBlockFrames);
    EXPECT_TRUE(device_->isPlaying(first));
    device_->update();

    // All at priority 0 and equally loud, so the oldest is stolen.
    EXPECT_FALSE(device_->isPlaying(first));
    EXPECT_TRUE(device_->isPlaying(second));
    EXPECT_TRUE(device_->isPlaying(third));
    EXPECT_TRUE(messages_.empty());
}

TEST_F(AudioDeviceTest, SetBusVolume_ZeroSilencesThatBusWithinTheRampLeavingOthers)
{
    makeDevice(desc());
    const BankLoad loaded = loadAndWait({sineEntry(kMusic), sineEntry(kSfx)});
    ASSERT_EQ(device_->bankState(loaded.bank), BankState::Ready);
    // Music on the left only, the effect on the right only.
    ASSERT_FALSE(device_->play(loaded.sounds[0], PlayParams{.pan = -1.0F}).isNull());
    ASSERT_FALSE(device_->play(loaded.sounds[1], PlayParams{.pan = 1.0F}).isNull());
    const std::vector<float> before = backend_->pull(kBlockFrames);
    ASSERT_GT(peak(before, 0), kAudible);
    ASSERT_GT(peak(before, 1), kAudible);

    device_->setBusVolume(kMusic, 0.0F);
    (void)backend_->pull(kRampFrames);
    const std::vector<float> after = backend_->pull(kBlockFrames);

    EXPECT_LT(peak(after, 0), 1e-6F);
    EXPECT_GT(peak(after, 1), kAudible);
}

TEST_F(AudioDeviceTest, UnloadBank_OfAPlayingBankFreesItsVoicesAndMemoryAfterAPullAndUpdate)
{
    // Room for one bank of the sine (38 400 bytes decoded) but not two.
    makeDevice(desc(8, 50000));
    const BankLoad playing = loadAndWait({sineEntry()});
    ASSERT_EQ(device_->bankState(playing.bank), BankState::Ready);
    const Handle<Voice> voice = device_->play(playing.sounds[0]);
    (void)backend_->pull(kBlockFrames);
    const BankLoad tooMany = loadAndWait({sineEntry()});
    const auto tooManyState = device_->bankState(tooMany.bank);
    ASSERT_FALSE(tooManyState.has_value());
    ASSERT_EQ(tooManyState.error().code, ErrorCode::OutOfMemory);

    device_->unloadBank(playing.bank);
    EXPECT_TRUE(device_->isPlaying(voice));
    (void)backend_->pull(kBlockFrames);
    device_->update();

    EXPECT_FALSE(device_->isPlaying(voice));
    const BankLoad fits = loadAndWait({sineEntry()});
    EXPECT_EQ(device_->bankState(fits.bank), BankState::Ready);
    EXPECT_TRUE(messages_.empty());
}

TEST_F(AudioDeviceTest, Update_ReportsARerouteNoticeAsOneWarning)
{
    makeDevice(desc());
    backend_->inject(BackendNotice::Rerouted);
    EXPECT_TRUE(messages_.empty());

    device_->update();
    device_->update();

    ASSERT_EQ(messages_.size(), 1U);
    EXPECT_EQ(messages_[0].severity, Severity::Warning);
}

TEST_F(AudioDeviceTest, Update_ReportsEachReroute)
{
    makeDevice(desc());
    backend_->inject(BackendNotice::Rerouted);
    backend_->inject(BackendNotice::Rerouted);

    device_->update();

    EXPECT_EQ(count(Severity::Warning), 2U);
}

TEST_F(AudioDeviceTest, Update_RestartsAnOutputTheSystemStopped)
{
    makeDevice(desc());
    ASSERT_EQ(backend_->starts(), 1U);
    backend_->stop(); // as the system would
    backend_->inject(BackendNotice::Stopped);

    device_->update();

    EXPECT_EQ(backend_->starts(), 2U);
    EXPECT_TRUE(backend_->running());
    EXPECT_TRUE(messages_.empty());
}

TEST_F(AudioDeviceTest, Update_ReportsAFailedRestartAsAnError)
{
    makeDevice(desc());
    backend_->stop();
    backend_->failStarts(ngen::makeError(ErrorCode::Internal, "ma_device_start failed: device lost (-101)"));
    backend_->inject(BackendNotice::Stopped);

    device_->update();

    ASSERT_EQ(messages_.size(), 1U);
    EXPECT_EQ(messages_[0].severity, Severity::Error);
    EXPECT_NE(messages_[0].text.find("ma_device_start failed: device lost (-101)"), std::string::npos)
        << messages_[0].text;
}

TEST_F(AudioDeviceTest, Play_AStreamedSoundTwiceCutsTheFirstAtOnceAndPlaysTheSecond)
{
    makeDevice(desc());
    const Handle<Sound> sound = readySine(true);

    const Handle<Voice> first = device_->play(sound);
    const Handle<Voice> second = device_->play(sound);
    // Shorter than a ramp, so only a voice ended at once, not one ramped out, is over by its end.
    static_assert(64 < kRampFrames);
    (void)backend_->pull(64);
    device_->update();

    EXPECT_FALSE(device_->isPlaying(first));
    EXPECT_TRUE(device_->isPlaying(second));
    EXPECT_GT(peak(backend_->pull(kBlockFrames)), kAudible);
    EXPECT_TRUE(messages_.empty());
}

namespace
{
    // A looping streamed WAV whose rewind at its end fails, so its stream ends early. `frames` above the
    // stream's buffer keeps the end out of the first fill.
    struct EarlyEndingStream
    {
        explicit EarlyEndingStream(const uint32_t frames) : wav(test::makeWav(48000, 1, frames))
        {
        }

        [[nodiscard]] BankEntry entry(const BusId bus = kMusic) const
        {
            return BankEntry{.source = test::callbackMisbehavingAtEnd(wav, test::EndMisbehaviour::FailSeekAfterEnd),
                             .format = SoundFormat::Wav, .streamed = true, .bus = bus, .looping = true};
        }

        std::vector<std::byte> wav; // the entry reads from it, so it outlives the entry
    };
} // namespace

TEST_F(AudioDeviceTest, Update_ReportsAStreamThatEndedEarlyOnceNamingTheEntryAndTheCall)
{
    makeDevice(desc());
    const EarlyEndingStream stream(1000);
    // The stream is the bank's second entry, so the warning's index shows it names the entry.
    const BankLoad loaded = loadAndWait({sineEntry(), stream.entry()});
    ASSERT_EQ(device_->bankState(loaded.bank), BankState::Ready);

    // The warning came with the update that finished the load; later updates add none.
    for (int i = 0; i < 5; ++i)
    {
        device_->update();
    }

    ASSERT_EQ(messages_.size(), 1U);
    EXPECT_EQ(messages_[0].severity, Severity::Warning);
    EXPECT_EQ(messages_[0].text.rfind("update:", 0), 0U) << messages_[0].text;
    EXPECT_NE(messages_[0].text.find("entry 1"), std::string::npos) << messages_[0].text;
    EXPECT_NE(messages_[0].text.find("ma_decoder_seek_to_pcm_frame"), std::string::npos) << messages_[0].text;
}

TEST_F(AudioDeviceTest, Update_ASoundWhoseStreamEndedEarlyPlaysItsBufferedFramesThenEnds)
{
    makeDevice(desc());
    const EarlyEndingStream stream(1000);
    const BankLoad loaded = loadAndWait({stream.entry()});
    ASSERT_EQ(device_->bankState(loaded.bank), BankState::Ready);
    const Handle<Voice> voice = device_->play(loaded.sounds[0]);
    ASSERT_FALSE(voice.isNull());

    EXPECT_GT(peak(backend_->pull(kBlockFrames)), kAudible); // the 1000 buffered frames are there
    device_->update();
    EXPECT_TRUE(device_->isPlaying(voice));
    (void)backend_->pull(2000);
    device_->update();

    EXPECT_FALSE(device_->isPlaying(voice));
    EXPECT_EQ(messages_.size(), 1U); // the early end only; no underrun or other warning
}

TEST_F(AudioDeviceTest, Update_ReportsAStreamFailureOfABankReleasedInTheSameUpdate)
{
    makeDevice(desc());
    // Longer than the stream's 24 000-frame buffer, so the end is only reached once it is drained.
    const EarlyEndingStream stream(30000);
    const BankLoad loaded = loadAndWait({stream.entry()});
    ASSERT_EQ(device_->bankState(loaded.bank), BankState::Ready);
    ASSERT_TRUE(messages_.empty());
    ASSERT_FALSE(device_->play(loaded.sounds[0]).isNull());
    (void)backend_->pull(20000);
    // The worker refills what was read, reaches the end of the data and fails to rewind. No update runs
    // meanwhile, so nothing has taken the failure.
    std::this_thread::sleep_for(300ms);

    device_->unloadBank(loaded.bank);
    (void)backend_->pull(kBlockFrames); // the mixer takes the release
    device_->update();

    ASSERT_EQ(messages_.size(), 1U);
    EXPECT_NE(messages_[0].text.find("ma_decoder_seek_to_pcm_frame"), std::string::npos) << messages_[0].text;
}

TEST_F(AudioDeviceTest, Update_ReportsGrownUnderrunsAsAWarning)
{
    makeDevice(desc());
    BankEntry entry = sineEntry(kMusic, true);
    entry.looping = true; // so the stream never ends and only runs dry
    const BankLoad loaded = loadAndWait({entry});
    ASSERT_EQ(device_->bankState(loaded.bank), BankState::Ready);
    ASSERT_FALSE(device_->play(loaded.sounds[0]).isNull());
    device_->update();
    ASSERT_TRUE(messages_.empty());

    // A second in one block: twice what the stream's half second of buffer holds.
    (void)backend_->pull(48000);
    device_->update();

    ASSERT_EQ(messages_.size(), 1U);
    EXPECT_EQ(messages_[0].severity, Severity::Warning);
    EXPECT_NE(messages_[0].text.find("underran"), std::string::npos) << messages_[0].text;
}

TEST_F(AudioDeviceTest, LoadBank_GivesAStreamHalfASecondOfBuffer)
{
    makeDevice(desc());
    BankEntry entry = sineEntry(kMusic, true);
    entry.looping = true;
    const BankLoad loaded = loadAndWait({entry});
    ASSERT_EQ(device_->bankState(loaded.bank), BankState::Ready);
    ASSERT_FALSE(device_->play(loaded.sounds[0]).isNull());

    // A Ready stream's buffer is full, so nearly all of its 24 000 frames play in one block without
    // running dry. A shorter buffer would underrun; a longer one would fail Update_ReportsGrownUnderrunsAsAWarning.
    (void)backend_->pull(23000);
    device_->update();

    EXPECT_TRUE(messages_.empty());
}

TEST_F(AudioDeviceTest, Play_ReturnsNullOnceTwiceMaxVoicesHandlesAreLive)
{
    makeDevice(desc(1));
    const Handle<Sound> sound = readySine();

    EXPECT_FALSE(device_->play(sound).isNull());
    EXPECT_FALSE(device_->play(sound).isNull());
    EXPECT_TRUE(device_->play(sound).isNull());

    ASSERT_EQ(messages_.size(), 1U);
    EXPECT_EQ(messages_[0].severity, Severity::Warning);
}

TEST_F(AudioDeviceTest, Play_AndControlsReportAFullCommandQueue)
{
    makeDevice(desc(4096));
    const Handle<Sound> sound = readySine();

    // With no block pulled, nothing drains the queue.
    std::vector<Handle<Voice>> voices;
    for (int i = 0; i < 4096; ++i)
    {
        const Handle<Voice> voice = device_->play(sound);
        if (voice.isNull())
        {
            break;
        }
        voices.push_back(voice);
    }
    ASSERT_FALSE(voices.empty());
    ASSERT_LT(voices.size(), 4096U);
    ASSERT_EQ(messages_.size(), 1U);
    EXPECT_NE(messages_[0].text.find("queue is full"), std::string::npos) << messages_[0].text;

    device_->setMasterVolume(0.5F);
    ASSERT_EQ(messages_.size(), 2U);
    EXPECT_NE(messages_[1].text.find("setMasterVolume"), std::string::npos) << messages_[1].text;

    device_->setPosition(voices[0], Vec3{1.0F, 0.0F, 0.0F});
    device_->setListener(Listener{});
    ASSERT_EQ(messages_.size(), 4U);
    EXPECT_NE(messages_[2].text.find("setPosition"), std::string::npos) << messages_[2].text;
    EXPECT_NE(messages_[3].text.find("setListener"), std::string::npos) << messages_[3].text;
}

TEST_F(AudioDeviceTest, Play_WithANonFiniteParameterReturnsNullAndWarns)
{
    makeDevice(desc());
    const Handle<Sound> sound = readySine();

    EXPECT_TRUE(device_->play(sound, PlayParams{.volume = kNaN}).isNull());
    EXPECT_TRUE(device_->play(sound, PlayParams{.pitch = kInfinity}).isNull());
    EXPECT_TRUE(device_->play(sound, PlayParams{.pan = -kInfinity}).isNull());

    EXPECT_EQ(messages_.size(), 3U);
    EXPECT_EQ(count(Severity::Warning), 3U);
}

TEST_F(AudioDeviceTest, Play_WhoseVolumesMultiplyToInfinityReturnsNullAndWarns)
{
    makeDevice(desc());
    BankEntry entry = sineEntry();
    entry.volume = 3e38F; // finite, as is the play's volume, but not their product
    const BankLoad loaded = loadAndWait({entry});
    ASSERT_EQ(device_->bankState(loaded.bank), BankState::Ready);

    EXPECT_TRUE(device_->play(loaded.sounds[0], PlayParams{.volume = 2.0F}).isNull());

    ASSERT_EQ(messages_.size(), 1U);
    EXPECT_EQ(messages_[0].severity, Severity::Warning);
    EXPECT_NE(messages_[0].text.find("not finite"), std::string::npos) << messages_[0].text;
    // Nothing reached the mixer: the output stays silent rather than infinite.
    EXPECT_EQ(peak(backend_->pull(kBlockFrames)), 0.0F);
}

TEST(AudioDeviceSink, WithNoSinkDiagnosticsAreDiscarded)
{
    auto created = DeviceImpl::create(AudioDeviceDesc{.buses = {"sfx"}}, std::make_unique<FakeBackend>());
    ASSERT_TRUE(created.has_value());
    DeviceImpl &device = **created;

    // Each of these reports a warning; with no sink set it goes nowhere, and nothing throws.
    EXPECT_TRUE(device.play(Handle<Sound>{}).isNull());
    device.setMasterVolume(kNaN);
    device.update();
}

TEST_F(AudioDeviceTest, Controls_WithANonFiniteValueAreIgnoredAndWarn)
{
    makeDevice(desc());
    const Handle<Sound> sound = readySine();
    const Handle<Voice> voice = device_->play(sound);
    (void)backend_->pull(kBlockFrames);

    device_->setVolume(voice, kNaN);
    device_->setPitch(voice, kInfinity);
    device_->setPan(voice, kNaN);
    device_->setBusVolume(kMusic, kNaN);
    device_->setMasterVolume(-kInfinity);

    EXPECT_EQ(count(Severity::Warning), 5U);
    // Passed on, any of them would have made the output NaN or ended the voice early.
    const std::vector<float> block = backend_->pull(kBlockFrames);
    EXPECT_TRUE(std::ranges::none_of(block, [](const float sample) { return std::isnan(sample); }));
    EXPECT_GT(peak(block), kAudible);
    device_->update();
    EXPECT_TRUE(device_->isPlaying(voice));
}

TEST_F(AudioDeviceTest, Controls_IgnoreANullOrStaleVoiceHandle)
{
    makeDevice(desc());
    const Handle<Sound> sound = readySine();
    const Handle<Voice> ended = device_->play(sound);
    device_->stop(ended);
    (void)backend_->pull(kRampFrames + kBlockFrames);
    device_->update();
    ASSERT_FALSE(device_->isPlaying(ended));
    const Handle<Voice> live = device_->play(sound);
    (void)backend_->pull(kBlockFrames);

    for (const Handle<Voice> voice : {Handle<Voice>{}, ended})
    {
        device_->stop(voice);
        device_->setVolume(voice, 0.0F);
        device_->setPitch(voice, 2.0F);
        device_->setPan(voice, 1.0F);
        EXPECT_FALSE(device_->isPlaying(voice));
    }

    EXPECT_TRUE(messages_.empty());
    EXPECT_GT(peak(backend_->pull(kBlockFrames)), kAudible);
    device_->update();
    EXPECT_TRUE(device_->isPlaying(live));
}

TEST_F(AudioDeviceTest, Stop_EndsTheVoiceOnceItHasRampedOut)
{
    makeDevice(desc());
    const Handle<Voice> voice = device_->play(readySine());
    (void)backend_->pull(kBlockFrames);

    device_->stop(voice);
    (void)backend_->pull(kRampFrames + 64);
    device_->update();

    EXPECT_FALSE(device_->isPlaying(voice));
}

TEST_F(AudioDeviceTest, SetVolume_ZeroSilencesTheVoiceWithinTheRamp)
{
    makeDevice(desc());
    const Handle<Voice> voice = device_->play(readySine());
    (void)backend_->pull(kBlockFrames);

    device_->setVolume(voice, 0.0F);
    (void)backend_->pull(kRampFrames);

    EXPECT_LT(peak(backend_->pull(kBlockFrames)), 1e-6F);
    device_->update();
    EXPECT_TRUE(device_->isPlaying(voice));
}

TEST_F(AudioDeviceTest, SetPan_MovesTheVoiceToOneSide)
{
    makeDevice(desc());
    const Handle<Voice> voice = device_->play(readySine());
    (void)backend_->pull(kBlockFrames);

    device_->setPan(voice, 1.0F);
    const std::vector<float> block = backend_->pull(kBlockFrames);

    EXPECT_LT(peak(block, 0), 1e-6F);
    EXPECT_GT(peak(block, 1), kAudible);
}

TEST_F(AudioDeviceTest, SetPitch_TwoEndsTheSoundInHalfItsFrames)
{
    makeDevice(desc());
    const Handle<Voice> voice = device_->play(readySine());

    device_->setPitch(voice, 2.0F);
    (void)backend_->pull(kSineFrames / 2 + 64);
    device_->update();

    EXPECT_FALSE(device_->isPlaying(voice));
}

TEST_F(AudioDeviceTest, SetMasterVolume_ZeroSilencesEveryBusWithinTheRamp)
{
    makeDevice(desc());
    const BankLoad loaded = loadAndWait({sineEntry(kMusic), sineEntry(kSfx)});
    ASSERT_FALSE(device_->play(loaded.sounds[0]).isNull());
    ASSERT_FALSE(device_->play(loaded.sounds[1]).isNull());
    (void)backend_->pull(kBlockFrames);

    device_->setMasterVolume(0.0F);
    (void)backend_->pull(kRampFrames);

    EXPECT_LT(peak(backend_->pull(kBlockFrames)), 1e-6F);
}

TEST_F(AudioDeviceTest, Destroy_StopsTheBackendBeforeFreeingTheBanks)
{
    makeDevice(desc());
    // The token lives as long as any copy of the source, which the streamed bank holds until freed.
    std::weak_ptr<int> sourceAlive;
    {
        const auto token = std::make_shared<int>(0);
        sourceAlive = token;
        ReadCallback source = test::callbackOver(test::oggSine());
        source.read = [inner = source.read, token](const std::span<std::byte> out) { return inner(out); };
        const BankEntry entry{.source = std::move(source), .format = SoundFormat::OggVorbis, .streamed = true};
        const BankLoad loaded = loadAndWait({entry});
        ASSERT_EQ(device_->bankState(loaded.bank), BankState::Ready);
        ASSERT_FALSE(device_->play(loaded.sounds[0]).isNull());
    }
    (void)backend_->pull(kBlockFrames);
    bool banksAliveAtStop = false;
    backend_->onStop([&] { banksAliveAtStop = !sourceAlive.expired(); });

    device_.reset();

    EXPECT_TRUE(banksAliveAtStop);
    EXPECT_TRUE(sourceAlive.expired());
}

TEST_F(AudioDeviceTest, Destroy_WhileABankLoadsReturnsOnceTheLoadsWorkEnds)
{
    makeDevice(desc());
    std::atomic<bool> readStarted{false};
    std::atomic<bool> release{false};
    std::atomic<bool> readReturned{false};
    {
        ReadCallback blocking = test::callbackOver(test::oggSine());
        blocking.read = [inner = blocking.read, &readStarted, &release, &readReturned](const std::span<std::byte> out)
        {
            if (!readStarted.exchange(true))
            {
                while (!release)
                {
                    std::this_thread::sleep_for(1ms);
                }
                readReturned = true;
            }
            return inner(out);
        };
        const BankEntry entry{.source = std::move(blocking), .format = SoundFormat::OggVorbis, .streamed = true};
        ASSERT_TRUE(device_->loadBank(std::vector<BankEntry>{entry}).has_value());
    }
    ASSERT_TRUE(updateUntil([&readStarted] { return readStarted.load(); }));

    // Ends the load's read only once the destructor has had time to begin waiting for it.
    std::thread releaser([&release] {
        std::this_thread::sleep_for(50ms);
        release = true;
    });
    device_.reset();
    releaser.join();

    EXPECT_TRUE(readReturned);
}

namespace
{
    // The full-scale 16-bit sample decodes to just under 1.
    constexpr float kTolerance = 1e-3F;
    // Gain 1/4 at distance 4 (minDistance 1), centred: 0.25 * cos(pi/4).
    constexpr float kQuarterCentred = 0.17678F;

    // A mono WAV of full-scale constant, 2 s long, so it outlasts a test's pulls.
    struct ConstantSound
    {
        ConstantSound() : wav(test::makeConstantWav(48000, 1, 96000, 32767))
        {
        }

        [[nodiscard]] BankEntry entry() const
        {
            return BankEntry{.source = std::span<const std::byte>(wav), .format = SoundFormat::Wav, .bus = kMusic};
        }

        std::vector<std::byte> wav; // the entry reads from it, so it outlives the entry
    };

    // A spatial play at `position`; the default listener is at the origin looking down -z.
    PlayParams spatialAt(const Vec3 position, const float minDistance = 1.0F, const float maxDistance = 50.0F)
    {
        return PlayParams{.spatial = SpatialParams{.position = position, .minDistance = minDistance,
                                                   .maxDistance = maxDistance}};
    }
} // namespace

TEST_F(AudioDeviceTest, Play_SpatialConstantMonoInFrontAtDistance4IsAQuarterCentredAfterTheRamp)
{
    makeDevice(desc());
    const ConstantSound constant;
    const BankLoad loaded = loadAndWait({constant.entry()});
    ASSERT_EQ(device_->bankState(loaded.bank), BankState::Ready);

    ASSERT_FALSE(device_->play(loaded.sounds[0], spatialAt(Vec3{0.0F, 0.0F, -4.0F})).isNull());
    (void)backend_->pull(kRampFrames);
    const std::vector<float> block = backend_->pull(kBlockFrames);

    EXPECT_NEAR(block[0], kQuarterCentred, kTolerance);
    EXPECT_NEAR(block[1], kQuarterCentred, kTolerance);
    EXPECT_NEAR(block[block.size() - 2], kQuarterCentred, kTolerance);
    EXPECT_NEAR(block[block.size() - 1], kQuarterCentred, kTolerance);
    EXPECT_TRUE(messages_.empty());
}

TEST_F(AudioDeviceTest, Play_SpatialMaxDistanceEqualToMinDistanceReturnsNullAndReportsOneWarning)
{
    makeDevice(desc());
    const Handle<Sound> sound = readySine();

    const Handle<Voice> voice = device_->play(sound, spatialAt(Vec3{0.0F, 0.0F, -4.0F}, 2.0F, 2.0F));

    EXPECT_TRUE(voice.isNull());
    ASSERT_EQ(messages_.size(), 1U);
    EXPECT_EQ(messages_[0].severity, Severity::Warning);
    EXPECT_NE(messages_[0].text.find("play"), std::string::npos) << messages_[0].text;
    EXPECT_NE(messages_[0].text.find("maxDistance"), std::string::npos) << messages_[0].text;
}

TEST_F(AudioDeviceTest, Play_SpatialValuesThatAreInvalidReturnNullAndReportOneWarningEach)
{
    makeDevice(desc());
    const Handle<Sound> sound = readySine();
    struct Case
    {
        PlayParams params;
        std::string valueName; // what the warning names
    };
    const std::vector<Case> invalid = {
        {spatialAt(Vec3{kNaN, 0.0F, 0.0F}), "position"},
        {spatialAt(Vec3{0.0F, kInfinity, 0.0F}), "position"},
        {spatialAt(Vec3{}, kNaN, 10.0F), "minDistance"},
        {spatialAt(Vec3{}, 1.0F, kInfinity), "maxDistance"},
        {spatialAt(Vec3{}, 0.0F, 10.0F), "minDistance"},
        {spatialAt(Vec3{}, -1.0F, 10.0F), "minDistance"},
        {spatialAt(Vec3{}, 5.0F, 4.0F), "maxDistance"},
    };

    for (const Case &c : invalid)
    {
        const size_t before = messages_.size();
        EXPECT_TRUE(device_->play(sound, c.params).isNull());
        ASSERT_EQ(messages_.size(), before + 1);
        EXPECT_EQ(messages_.back().severity, Severity::Warning);
        EXPECT_NE(messages_.back().text.find("play"), std::string::npos) << messages_.back().text;
        EXPECT_NE(messages_.back().text.find(c.valueName), std::string::npos) << messages_.back().text;
    }
}

TEST_F(AudioDeviceTest, Play_SpatialValuesAreCheckedBeforeTheSoundHandle)
{
    makeDevice(desc());

    EXPECT_TRUE(device_->play(Handle<Sound>{}, spatialAt(Vec3{kNaN, 0.0F, 0.0F})).isNull());

    ASSERT_EQ(messages_.size(), 1U);
    EXPECT_NE(messages_[0].text.find("spatial"), std::string::npos) << messages_[0].text;
}

TEST_F(AudioDeviceTest, Play_SpatialWithValidValuesPlaysWithoutAWarning)
{
    makeDevice(desc());
    const Handle<Sound> sound = readySine();

    EXPECT_FALSE(device_->play(sound, spatialAt(Vec3{1.0F, 2.0F, 3.0F}, 0.5F, 0.75F)).isNull());
    EXPECT_TRUE(messages_.empty());
}

TEST_F(AudioDeviceTest, SetPosition_MovesASpatialVoiceToTheListenersRight)
{
    makeDevice(desc());
    const ConstantSound constant;
    const BankLoad loaded = loadAndWait({constant.entry()});
    const Handle<Voice> voice = device_->play(loaded.sounds[0], spatialAt(Vec3{0.0F, 0.0F, -4.0F}));
    ASSERT_FALSE(voice.isNull());
    (void)backend_->pull(kRampFrames);

    // The listener's right is forward x up = +x: gain 1/4, all of it on the right.
    device_->setPosition(voice, Vec3{4.0F, 0.0F, 0.0F});
    (void)backend_->pull(kRampFrames);
    const std::vector<float> block = backend_->pull(kBlockFrames);

    EXPECT_NEAR(block[0], 0.0F, kTolerance);
    EXPECT_NEAR(block[1], 0.25F, kTolerance);
    EXPECT_TRUE(messages_.empty());
}

TEST_F(AudioDeviceTest, SetPosition_NonFiniteCoordinateReportsOneWarningEvenOnANullHandle)
{
    makeDevice(desc());

    device_->setPosition(Handle<Voice>{}, Vec3{kNaN, 0.0F, 0.0F});

    ASSERT_EQ(messages_.size(), 1U);
    EXPECT_EQ(messages_[0].severity, Severity::Warning);
    EXPECT_NE(messages_[0].text.find("setPosition"), std::string::npos) << messages_[0].text;
}

TEST_F(AudioDeviceTest, SetPosition_NonFiniteCoordinateOnALiveVoiceIsIgnored)
{
    makeDevice(desc());
    const ConstantSound constant;
    const BankLoad loaded = loadAndWait({constant.entry()});
    const Handle<Voice> voice = device_->play(loaded.sounds[0], spatialAt(Vec3{0.0F, 0.0F, -4.0F}));
    (void)backend_->pull(kRampFrames);

    device_->setPosition(voice, Vec3{0.0F, kInfinity, 0.0F});
    (void)backend_->pull(kRampFrames);
    const std::vector<float> block = backend_->pull(kBlockFrames);

    EXPECT_EQ(messages_.size(), 1U);
    EXPECT_NEAR(block[0], kQuarterCentred, kTolerance);
}

TEST_F(AudioDeviceTest, SetPosition_NullAndNonSpatialVoicesAreIgnoredWithoutWarning)
{
    makeDevice(desc());
    const ConstantSound constant;
    const BankLoad loaded = loadAndWait({constant.entry()});
    const Handle<Voice> plain = device_->play(loaded.sounds[0]);
    (void)backend_->pull(kRampFrames);
    const std::vector<float> before = backend_->pull(kBlockFrames);

    device_->setPosition(Handle<Voice>{}, Vec3{1.0F, 2.0F, 3.0F});
    device_->setPosition(plain, Vec3{100.0F, 0.0F, 0.0F});
    (void)backend_->pull(kRampFrames);
    const std::vector<float> after = backend_->pull(kBlockFrames);

    EXPECT_TRUE(messages_.empty());
    EXPECT_NEAR(after[0], before[0], kTolerance);
    EXPECT_NEAR(after[1], before[1], kTolerance);
}

TEST_F(AudioDeviceTest, SetListener_ValidListenerChangesTheOutput)
{
    makeDevice(desc());
    const ConstantSound constant;
    const BankLoad loaded = loadAndWait({constant.entry()});
    ASSERT_FALSE(device_->play(loaded.sounds[0], spatialAt(Vec3{0.0F, 0.0F, -4.0F})).isNull());
    (void)backend_->pull(kRampFrames);

    // Two units closer: gain 1/2, still centred.
    device_->setListener(Listener{.position = Vec3{0.0F, 0.0F, -2.0F}});
    (void)backend_->pull(kRampFrames);
    const std::vector<float> block = backend_->pull(kBlockFrames);

    EXPECT_NEAR(block[0], 0.5F * 0.70711F, kTolerance);
    EXPECT_NEAR(block[1], 0.5F * 0.70711F, kTolerance);
    EXPECT_TRUE(messages_.empty());
}

TEST_F(AudioDeviceTest, SetListener_ParallelForwardAndUpReportsOneWarningAndChangesNoOutput)
{
    makeDevice(desc());
    const ConstantSound constant;
    const BankLoad loaded = loadAndWait({constant.entry()});
    ASSERT_FALSE(device_->play(loaded.sounds[0], spatialAt(Vec3{0.0F, 0.0F, -4.0F})).isNull());
    (void)backend_->pull(kRampFrames);

    device_->setListener(Listener{.forward = Vec3{0.0F, 1.0F, 0.0F}, .up = Vec3{0.0F, 2.0F, 0.0F}});
    (void)backend_->pull(kRampFrames);
    const std::vector<float> block = backend_->pull(kBlockFrames);

    ASSERT_EQ(messages_.size(), 1U);
    EXPECT_EQ(messages_[0].severity, Severity::Warning);
    EXPECT_NE(messages_[0].text.find("setListener"), std::string::npos) << messages_[0].text;
    EXPECT_NEAR(block[0], kQuarterCentred, kTolerance);
    EXPECT_NEAR(block[1], kQuarterCentred, kTolerance);
}

TEST_F(AudioDeviceTest, SetListener_NonFiniteOrZeroLengthOrAntiparallelValuesEachReportOneWarning)
{
    makeDevice(desc());
    const std::vector<Listener> invalid = {
        Listener{.position = Vec3{kNaN, 0.0F, 0.0F}},
        Listener{.forward = Vec3{0.0F, kInfinity, 0.0F}},
        Listener{.up = Vec3{0.0F, 0.0F, kNaN}},
        Listener{.forward = Vec3{0.0F, 0.0F, 0.0F}},
        Listener{.up = Vec3{0.0F, 0.0F, 0.0F}},
        Listener{.forward = Vec3{0.0F, 1.0F, 0.0F}, .up = Vec3{0.0F, -3.0F, 0.0F}},
        // Finite and non-zero, but the mixer's float normalise would give a NaN or zero right axis.
        Listener{.forward = Vec3{1e-30F, 0.0F, 0.0F}},
        Listener{.forward = Vec3{1e20F, 0.0F, 0.0F}},
        Listener{.up = Vec3{0.0F, 1e-30F, 0.0F}},
        Listener{.up = Vec3{0.0F, 1e20F, 0.0F}},
    };

    for (const Listener &listener : invalid)
    {
        device_->setListener(listener);
    }

    EXPECT_EQ(count(Severity::Warning), invalid.size());
    EXPECT_EQ(messages_.size(), invalid.size());
}

TEST_F(AudioDeviceTest, SetListener_NearlyParallelButAboveTheToleranceIsAccepted)
{
    makeDevice(desc());

    // |forward x up| is about 1e-3 of the lengths' product, far above 1e-6.
    device_->setListener(Listener{.forward = Vec3{0.0F, 1.0F, 0.0F}, .up = Vec3{0.001F, 1.0F, 0.0F}});

    EXPECT_TRUE(messages_.empty());
}
