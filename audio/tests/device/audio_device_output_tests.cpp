// Spec: audio-device. Behaviour changes go through it.
#include <ngen/audio/audio_device.h>

#include "common/test_sound_data.h"
#include "common/wait_until.h"

#include <gtest/gtest.h>

#include <chrono>
#include <functional>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

using namespace ngen::audio;
using namespace std::chrono_literals;
using ngen::Handle;
using ngen::audio::test::waitUntil;

namespace
{
    // Calls update() about every millisecond, as a game's frames would, until `condition` holds; false
    // if it never does.
    bool updateUntil(AudioDevice &device, const std::function<bool()> &condition)
    {
        return waitUntil(
            [&]
            {
                device.update();
                return condition();
            });
    }
} // namespace

TEST(AudioDeviceOutput, PlayingASoundToItsEndOnTheDefaultOutputSendsNothingToTheSink)
{
    std::vector<std::string> messages;
    {
        auto created = AudioDevice::create(AudioDeviceDesc{
            .buses = {"sfx"},
            .messageSink = [&messages](Severity, const std::string_view text) { messages.emplace_back(text); },
        });
        ASSERT_TRUE(created.has_value()) << created.error().message;
        AudioDevice device = std::move(*created);

        const std::vector<BankEntry> entries{BankEntry{.source = test::oggSine(), .format = SoundFormat::OggVorbis}};
        const auto loaded = device.loadBank(entries);
        ASSERT_TRUE(loaded.has_value()) << loaded.error().message;
        ASSERT_TRUE(updateUntil(device, [&] { return device.bankState(loaded->bank) == BankState::Ready; }));

        const Handle<Voice> voice = device.play(loaded->sounds[0]);
        ASSERT_FALSE(voice.isNull());
        EXPECT_TRUE(updateUntil(device, [&] { return !device.isPlaying(voice); }));
    }

    for (const std::string &message : messages)
    {
        ADD_FAILURE() << "message sink: " << message;
    }
}
