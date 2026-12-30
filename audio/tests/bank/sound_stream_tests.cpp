// Spec: sound-bank. Behaviour changes go through it.
#include "bank/sound_stream.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <cstdint>
#include <expected>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <vector>

using namespace ngen::audio;

namespace
{
    constexpr uint32_t kBufferFrames = 4800;

    // Mono frames of a constant, then an error from its read, as a decoder reports a read it can't finish.
    // A miniaudio decoder rarely does that for a real file, so the double stands in for one.
    class FailingSource final : public PcmSource
    {
    public:
        explicit FailingSource(const uint32_t framesBeforeError) : remaining_(framesBeforeError)
        {
        }

        uint32_t channels() const override
        {
            return 1;
        }

        std::expected<uint32_t, ngen::Error> read(const std::span<float> samples) override
        {
            if (remaining_ == 0)
            {
                return std::unexpected(
                    ngen::makeError(ngen::ErrorCode::Internal, "ma_decoder_read_pcm_frames failed with result -17"));
            }
            const auto frames = static_cast<uint32_t>(std::min<size_t>(samples.size(), remaining_));
            std::fill_n(samples.begin(), frames, 0.5F);
            remaining_ -= frames;
            return frames;
        }

        std::expected<void, ngen::Error> seekToStart() override
        {
            return {};
        }

    private:
        uint32_t remaining_;
    };

    uint32_t drain(StreamBuffer &buffer)
    {
        std::vector<float> frames(512);
        uint32_t total = 0;
        for (uint32_t read = buffer.read(frames); read > 0; read = buffer.read(frames))
        {
            total += read;
        }
        return total;
    }
} // namespace

TEST(SoundStream, Refill_AReadErrorEndsTheBufferAfterItsFramesAndRecordsTheCallAndResult)
{
    SoundStream stream(std::make_unique<FailingSource>(1000), kBufferFrames, false);

    stream.refill();

    EXPECT_EQ(drain(stream.buffer()), 1000U);
    EXPECT_TRUE(stream.buffer().ended());
    const std::optional<std::string> failure = stream.takeFailure();
    ASSERT_TRUE(failure.has_value());
    EXPECT_NE(failure->find("ma_decoder_read_pcm_frames"), std::string::npos) << *failure;
    EXPECT_NE(failure->find("-17"), std::string::npos) << *failure;
}

TEST(SoundStream, TakeFailure_ReportsAFailureOnceHoweverOftenItIsAsked)
{
    SoundStream stream(std::make_unique<FailingSource>(1000), kBufferFrames, true);
    stream.refill();

    EXPECT_TRUE(stream.takeFailure().has_value());
    EXPECT_FALSE(stream.takeFailure().has_value());
    stream.refill(); // a failed stream stays failed and is not reported again
    EXPECT_FALSE(stream.takeFailure().has_value());
}

TEST(SoundStream, TakeFailure_IsEmptyForAStreamThatHasNotFailed)
{
    SoundStream stream(std::make_unique<FailingSource>(100000), kBufferFrames, false);
    stream.refill();

    EXPECT_FALSE(stream.takeFailure().has_value());
    EXPECT_FALSE(stream.buffer().ended());
}
