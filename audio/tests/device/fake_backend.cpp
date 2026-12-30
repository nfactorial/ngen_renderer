// Spec: audio-device. Behaviour changes go through it.
#include "device/fake_backend.h"

#include <gtest/gtest.h>

#include <utility>

namespace ngen::audio::test
{
    std::expected<void, Error> FakeBackend::start(RenderFunction &render)
    {
        ++starts_;
        if (startError_)
        {
            return std::unexpected(*startError_);
        }
        render_ = &render;
        running_ = true;
        return {};
    }

    void FakeBackend::stop()
    {
        running_ = false;
        if (onStop_)
        {
            onStop_();
        }
    }

    std::vector<BackendNotice> FakeBackend::takeNotices()
    {
        return std::exchange(notices_, {});
    }

    std::vector<float> FakeBackend::pull(const uint32_t frames)
    {
        std::vector<float> block(static_cast<size_t>(frames) * 2);
        EXPECT_TRUE(running_) << "pull: the backend is not running";
        if (running_)
        {
            render_->render(block);
        }
        return block;
    }

    void FakeBackend::inject(const BackendNotice notice)
    {
        notices_.push_back(notice);
    }

    void FakeBackend::failStarts(std::optional<Error> error)
    {
        startError_ = std::move(error);
    }

    void FakeBackend::onStop(std::function<void()> callback)
    {
        onStop_ = std::move(callback);
    }

    bool FakeBackend::running() const
    {
        return running_;
    }

    uint32_t FakeBackend::starts() const
    {
        return starts_;
    }
} // namespace ngen::audio::test
