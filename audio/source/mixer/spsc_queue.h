// Spec: audio-mixer. Behaviour changes go through it.
#pragma once

#include <atomic>
#include <cstdint>
#include <vector>

namespace ngen::audio
{
    // A fixed-capacity lock-free queue with exactly one writer thread and one reader thread. Push
    // and pop never allocate, lock or wait: the storage is allocated in the constructor.
    template <typename T>
    class SpscQueue
    {
        static_assert(std::atomic<uint32_t>::is_always_lock_free);

    public:
        // One slot more than the capacity stays empty, so a full queue and an empty one differ.
        explicit SpscQueue(const uint32_t capacity) : slots_(capacity + 1)
        {
        }

        // Writer thread. False when the queue is full, and the value is not queued.
        [[nodiscard]] bool push(const T &value)
        {
            const uint32_t tail = tail_.load(std::memory_order_relaxed);
            const uint32_t next = advance(tail);
            if (next == head_.load(std::memory_order_acquire))
            {
                return false;
            }
            slots_[tail] = value;
            tail_.store(next, std::memory_order_release);
            return true;
        }

        // Reader thread. Takes the oldest value; false when there is none.
        [[nodiscard]] bool pop(T &value)
        {
            const uint32_t head = head_.load(std::memory_order_relaxed);
            if (head == tail_.load(std::memory_order_acquire))
            {
                return false;
            }
            value = slots_[head];
            head_.store(advance(head), std::memory_order_release);
            return true;
        }

    private:
        [[nodiscard]] uint32_t advance(const uint32_t slot) const
        {
            return slot + 1 == slots_.size() ? 0 : slot + 1;
        }

        std::vector<T> slots_;
        std::atomic<uint32_t> head_{0}; // the next slot to pop; written only by the reader
        std::atomic<uint32_t> tail_{0}; // the next slot to push; written only by the writer
    };
} // namespace ngen::audio
