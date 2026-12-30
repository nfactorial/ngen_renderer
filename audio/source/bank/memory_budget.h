// Spec: sound-bank. Behaviour changes go through it.
#pragma once

#include <atomic>
#include <cstddef>

namespace ngen::audio
{
    // The bytes a bank store may hold in resident PCM and stream buffers. The worker reserves while it
    // decodes, the game thread releases, so the count is atomic.
    class MemoryBudget
    {
    public:
        explicit MemoryBudget(const size_t limit) : limit_(limit)
        {
        }

        // Counts `bytes` against the budget, unless that would pass it; then nothing is counted.
        [[nodiscard]] bool tryReserve(const size_t bytes)
        {
            size_t used = used_.load(std::memory_order_relaxed);
            do
            {
                if (bytes > limit_ - used)
                {
                    return false;
                }
            } while (!used_.compare_exchange_weak(used, used + bytes, std::memory_order_relaxed));
            return true;
        }

        void release(const size_t bytes)
        {
            used_.fetch_sub(bytes, std::memory_order_relaxed);
        }

        [[nodiscard]] size_t free() const
        {
            return limit_ - used_.load(std::memory_order_relaxed);
        }

    private:
        size_t limit_;
        std::atomic<size_t> used_{0};
    };
} // namespace ngen::audio
