// Spec: audio-device. Behaviour changes go through it.
#pragma once

#include "device/audio_backend.h"

#include <cstdint>
#include <functional>
#include <optional>
#include <vector>

namespace ngen::audio::test
{
    // An output the test drives: start keeps the render function, and pull renders a block on the
    // test's own thread. The test can inject notices and make starts fail.
    class FakeBackend final : public AudioBackend
    {
    public:
        [[nodiscard]] std::expected<void, Error> start(RenderFunction &render) override;
        void stop() override;
        [[nodiscard]] std::vector<BackendNotice> takeNotices() override;

        // Renders `frames` frames of stereo output, 2 floats per frame. The backend must be running.
        [[nodiscard]] std::vector<float> pull(uint32_t frames);

        // Taken by the next takeNotices.
        void inject(BackendNotice notice);
        // Every later start fails with `error`; nullopt lets them succeed again.
        void failStarts(std::optional<Error> error);
        // Called on each stop, before it returns.
        void onStop(std::function<void()> callback);

        [[nodiscard]] bool running() const;
        [[nodiscard]] uint32_t starts() const;

    private:
        RenderFunction *render_ = nullptr;
        bool running_ = false;
        uint32_t starts_ = 0;
        std::optional<Error> startError_;
        std::vector<BackendNotice> notices_;
        std::function<void()> onStop_;
    };
} // namespace ngen::audio::test
