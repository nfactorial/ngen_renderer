// Spec: audio-mixer. Behaviour changes go through it.
#include "mixer/mixer.h"

#include <gtest/gtest.h>

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <new>
#include <variant>
#include <vector>

using namespace ngen::audio;
using ngen::Handle;

// Every allocation in the test executable goes through these, so a test can count them. The array
// and nothrow forms call these by default.
namespace
{
    std::atomic<size_t> gAllocations{0};
} // namespace

void *operator new(const std::size_t size)
{
    gAllocations.fetch_add(1, std::memory_order_relaxed);
    if (void *const memory = std::malloc(size == 0 ? 1 : size))
    {
        return memory;
    }
    throw std::bad_alloc();
}

void operator delete(void *const memory) noexcept
{
    std::free(memory);
}

void operator delete(void *const memory, std::size_t) noexcept
{
    std::free(memory);
}

namespace
{
    size_t allocations()
    {
        return gAllocations.load(std::memory_order_relaxed);
    }
} // namespace

TEST(MixerAllocation, ReplacedOperatorNewCountsAllocations)
{
    const size_t before = allocations();
    void *const memory = ::operator new(16);
    const size_t after = allocations();
    ::operator delete(memory);

    EXPECT_EQ(after, before + 1);
}

TEST(MixerAllocation, RenderNeverAllocatesThroughPlayStopStealingAndReleaseBank)
{
    constexpr uint32_t kBlockFrames = 128;
    constexpr uint32_t kIterations = 50;
    Mixer mixer(MixerDesc{.busCount = 2, .maxVoices = 4, .queueCapacity = 32});
    const std::vector<float> longSound(4096, 0.25F);
    const std::vector<float> shortSound(2 * 10, 0.25F);
    const std::vector<float> streamFrames(2 * 2 * kBlockFrames, 0.25F);
    StreamBuffer stream(2, 4 * kBlockFrames);
    std::vector<float> output(2 * kBlockFrames);
    std::array<uint64_t, 5> voicesEnded{}; // by EndReason
    uint64_t banksReleased = 0;
    uint32_t refused = 0;
    uint32_t nextVoice = 1;

    const auto send = [&mixer, &refused](const MixerCommand &command) {
        if (!mixer.send(command))
        {
            ++refused;
        }
    };
    const auto renderBlocks = [&](const uint32_t blocks) {
        for (uint32_t block = 0; block < blocks; ++block)
        {
            mixer.render(output);
            MixerEvent event;
            while (mixer.receive(event))
            {
                if (const auto *const voiceEnded = std::get_if<VoiceEnded>(&event))
                {
                    ++voicesEnded[static_cast<size_t>(voiceEnded->reason)];
                }
                else
                {
                    ++banksReleased;
                }
            }
        }
    };

    const size_t before = allocations();
    for (uint32_t iteration = 0; iteration < kIterations; ++iteration)
    {
        const uint64_t bank = iteration;
        const Play looping{.source = ResidentSound{longSound.data(), 1, longSound.size()}, .bus = 1, .soundId = 1,
                           .bankId = bank, .volume = 0.5F, .pan = -0.5F, .looping = true};
        Play play = looping;

        // Fill the four slots: three resident voices and a streamed one. Every other iteration the
        // stream has frames for two blocks, then starves; otherwise it starves at once.
        for (int i = 0; i < 3; ++i)
        {
            play.voice = Handle<Voice>{nextVoice++, 1};
            send(play);
        }
        send(Play{.voice = Handle<Voice>{nextVoice++, 1}, .source = &stream, .soundId = 100, .bankId = bank,
                  .maxConcurrent = 1, .onLimit = LimitPolicy::StopOldest});
        if (iteration % 2 == 0)
        {
            static_cast<void>(stream.write(streamFrames));
        }
        renderBlocks(1);

        // Full slots: a higher priority steals, a lower one is dropped. Sound limits drop and steal.
        const Handle<Voice> loud{nextVoice++, 1};
        send(Play{.voice = loud, .source = looping.source, .bankId = bank, .priority = 1});
        send(Play{.voice = Handle<Voice>{nextVoice++, 1}, .source = looping.source, .bankId = bank, .priority = -1});
        play.voice = Handle<Voice>{nextVoice++, 1};
        play.maxConcurrent = 1;
        play.onLimit = LimitPolicy::Ignore;
        send(play);
        play.voice = Handle<Voice>{nextVoice++, 1};
        play.maxConcurrent = 2;
        play.onLimit = LimitPolicy::StopQuietest;
        send(play);
        renderBlocks(1);

        // Controls, then a stop that runs to its end.
        send(SetVolume{.voice = loud, .volume = 0.75F});
        send(SetPitch{.voice = loud, .pitch = 1.5F});
        send(SetPan{.voice = loud, .pan = 0.5F});
        send(SetBusVolume{.bus = 1, .volume = iteration % 2 == 0 ? 0.5F : 1.0F});
        send(SetMasterVolume{iteration % 3 == 0 ? 0.8F : 1.0F});
        // A spatial voice steals a slot, then moves, and the listener moves.
        const Handle<Voice> spatial{nextVoice++, 1};
        send(Play{.voice = spatial, .source = looping.source, .bankId = bank, .priority = 2, .spatial = true,
                  .position = Vec3{2.0F, 0.0F, -3.0F}});
        send(SetPosition{.voice = spatial, .position = Vec3{-4.0F, 1.0F, 5.0F}});
        send(SetListener{Listener{.position = Vec3{1.0F, 0.0F, 0.0F}, .forward = Vec3{1.0F, 0.0F, 0.0F}}});
        send(Stop{loud});
        renderBlocks(kRampFrames / kBlockFrames + 1);

        // A short stereo sound at a high priority takes the free slot and finishes.
        send(Play{.voice = Handle<Voice>{nextVoice++, 1},
                  .source = ResidentSound{shortSound.data(), 2, shortSound.size() / 2}, .bankId = bank,
                  .priority = 3});
        renderBlocks(1);

        send(ReleaseBank{bank});
        renderBlocks(1);
    }
    const size_t after = allocations();

    EXPECT_EQ(after, before);
    EXPECT_EQ(refused, 0U);
    // The scenario did end voices in every way, underrun and release every bank.
    for (const EndReason reason : {EndReason::Finished, EndReason::Stopped, EndReason::Stolen, EndReason::Dropped,
                                   EndReason::Released})
    {
        EXPECT_GT(voicesEnded[static_cast<size_t>(reason)], 0U) << "reason " << static_cast<int>(reason);
    }
    EXPECT_EQ(banksReleased, kIterations);
    EXPECT_GE(mixer.underrunCount(), kIterations);
}
