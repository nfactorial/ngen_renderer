// Spec: audio-mixer. Behaviour changes go through it.
#include "mixer/stream_buffer.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <cstdint>
#include <numeric>
#include <span>
#include <thread>
#include <vector>

using namespace ngen::audio;

namespace
{
    // Mono frames first, first + 1, ….
    std::vector<float> sequence(const float first, const size_t frames)
    {
        std::vector<float> samples(frames);
        std::iota(samples.begin(), samples.end(), first);
        return samples;
    }
} // namespace

TEST(StreamBuffer, CapacityEightWritesEightOfTenThenFiveAfterReadingFiveAndReadsInOrder)
{
    StreamBuffer buffer(1, 8);

    EXPECT_EQ(buffer.write(sequence(0.0F, 10)), 8U);

    std::vector<float> firstRead(5);
    EXPECT_EQ(buffer.read(firstRead), 5U);
    EXPECT_EQ(firstRead, sequence(0.0F, 5));

    EXPECT_EQ(buffer.write(sequence(100.0F, 5)), 5U);

    std::vector<float> secondRead(8);
    EXPECT_EQ(buffer.read(secondRead), 8U);
    EXPECT_EQ(secondRead, (std::vector<float>{5, 6, 7, 100, 101, 102, 103, 104}));
}

TEST(StreamBuffer, WriterAndReaderOnTwoThreadsSeeEveryFrameOnceInOrder)
{
    constexpr uint32_t kFrames = 1'000'000;
    StreamBuffer buffer(2, 1024);

    // Each frame is (n, -n); chunk sizes vary so the ring wraps at every offset.
    std::thread writer([&buffer] {
        std::vector<float> chunk;
        uint32_t next = 0;
        uint32_t chunkFrames = 1;
        while (next < kFrames)
        {
            const uint32_t frames = std::min(chunkFrames, kFrames - next);
            chunk.resize(static_cast<size_t>(frames) * 2);
            for (uint32_t i = 0; i < frames; ++i)
            {
                chunk[2 * i] = static_cast<float>(next + i);
                chunk[2 * i + 1] = -static_cast<float>(next + i);
            }
            uint32_t written = 0;
            while (written < frames)
            {
                written += buffer.write(std::span<const float>(chunk).subspan(static_cast<size_t>(written) * 2));
                std::this_thread::yield();
            }
            next += frames;
            chunkFrames = chunkFrames % 97 + 1;
        }
        buffer.markEnded();
    });

    uint32_t expected = 0;
    uint32_t mismatches = 0;
    std::vector<float> chunk(2 * 61);
    uint32_t chunkFrames = 1;
    while (!buffer.ended())
    {
        const uint32_t frames = buffer.read(std::span<float>(chunk).first(static_cast<size_t>(chunkFrames) * 2));
        for (uint32_t i = 0; i < frames; ++i)
        {
            const auto value = static_cast<float>(expected);
            if (chunk[2 * i] != value || chunk[2 * i + 1] != -value)
            {
                ++mismatches;
            }
            ++expected;
        }
        chunkFrames = chunkFrames % 61 + 1;
        if (frames == 0)
        {
            std::this_thread::yield();
        }
    }
    writer.join();

    EXPECT_EQ(expected, kFrames);
    EXPECT_EQ(mismatches, 0U);
}

TEST(StreamBuffer, WriteAfterMarkEndedWritesNothing)
{
    StreamBuffer buffer(1, 8);
    buffer.markEnded();

    EXPECT_EQ(buffer.write(sequence(0.0F, 4)), 0U);
    std::vector<float> samples(4);
    EXPECT_EQ(buffer.read(samples), 0U);
}

TEST(StreamBuffer, EndedOnlyOnceMarkedAndEveryFrameRead)
{
    StreamBuffer buffer(1, 8);
    EXPECT_FALSE(buffer.ended());

    EXPECT_EQ(buffer.write(sequence(0.0F, 3)), 3U);
    buffer.markEnded();
    EXPECT_FALSE(buffer.ended());

    std::vector<float> samples(2);
    EXPECT_EQ(buffer.read(samples), 2U);
    EXPECT_FALSE(buffer.ended());
    EXPECT_EQ(buffer.read(samples), 1U);
    EXPECT_TRUE(buffer.ended());
}

TEST(StreamBuffer, MarkEndedAgainDoesNothing)
{
    StreamBuffer buffer(1, 8);
    EXPECT_EQ(buffer.write(sequence(0.0F, 2)), 2U);
    buffer.markEnded();
    buffer.markEnded();

    EXPECT_FALSE(buffer.ended());
    std::vector<float> samples(4);
    EXPECT_EQ(buffer.read(samples), 2U);
    EXPECT_TRUE(buffer.ended());
}

TEST(StreamBuffer, WritableFramesIsTheFreeSpace)
{
    StreamBuffer buffer(2, 8);
    EXPECT_EQ(buffer.writableFrames(), 8U);

    const std::vector<float> threeFrames(6, 1.0F);
    EXPECT_EQ(buffer.write(threeFrames), 3U);
    EXPECT_EQ(buffer.writableFrames(), 5U);

    std::vector<float> twoFrames(4);
    EXPECT_EQ(buffer.read(twoFrames), 2U);
    EXPECT_EQ(buffer.writableFrames(), 7U);
}

TEST(StreamBuffer, StereoFramesKeepTheirChannelsAcrossTheWrap)
{
    StreamBuffer buffer(2, 3);
    std::vector<float> samples(4);

    EXPECT_EQ(buffer.write(std::vector<float>{1, -1, 2, -2}), 2U);
    EXPECT_EQ(buffer.read(samples), 2U);
    EXPECT_EQ(buffer.write(std::vector<float>{3, -3, 4, -4}), 2U);
    EXPECT_EQ(buffer.read(samples), 2U);
    EXPECT_EQ(samples, (std::vector<float>{3, -3, 4, -4}));
}

TEST(StreamBuffer, ReadOfAnEmptyBufferReadsNothing)
{
    StreamBuffer buffer(1, 4);
    std::vector<float> samples(4, 7.0F);

    EXPECT_EQ(buffer.read(samples), 0U);
    EXPECT_EQ(samples, std::vector<float>(4, 7.0F));
}

TEST(StreamBuffer, ReportsItsChannelsAndCapacity)
{
    const StreamBuffer buffer(2, 480);

    EXPECT_EQ(buffer.channels(), 2U);
    EXPECT_EQ(buffer.capacityFrames(), 480U);
}
