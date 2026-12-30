// Test helpers shared by the audio tests: waiting for another thread.
#pragma once

#include <chrono>
#include <functional>
#include <thread>

namespace ngen::audio::test
{
    // Generous, so a loaded machine never fails a test that would pass.
    inline constexpr std::chrono::seconds kTimeout{10};

    // Polls `condition` until it holds or kTimeout passes; returns whether it held.
    inline bool waitUntil(const std::function<bool()> &condition)
    {
        const auto deadline = std::chrono::steady_clock::now() + kTimeout;
        while (!condition())
        {
            if (std::chrono::steady_clock::now() >= deadline)
            {
                return false;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds{1});
        }
        return true;
    }
} // namespace ngen::audio::test
