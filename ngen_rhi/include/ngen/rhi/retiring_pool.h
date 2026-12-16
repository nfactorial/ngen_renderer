// Spec: rhi. Behaviour changes go through it.
#pragma once

#include <ngen/rhi/handle.h>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <utility>
#include <vector>

namespace ngen::rhi
{
    // A HandlePool plus the values retired from it, kept until the frames that may still use them have finished.
    // A retired value is destroyed only by freeFinished, clear or the destructor; its handle is stale from retire on.
    template <typename Tag, typename T>
    class RetiringPool
    {
    public:
        Handle<Tag> insert(T value)
        {
            return pool_.insert(std::move(value));
        }

        // The value, or nullptr for a null, stale or out-of-range handle.
        T *get(const Handle<Tag> handle)
        {
            return pool_.get(handle);
        }

        const T *get(const Handle<Tag> handle) const
        {
            return pool_.get(handle);
        }

        // Moves the value out of the pool, marked with the number of frames begun; a handle get would reject is
        // ignored.
        void retire(const Handle<Tag> handle, const uint64_t framesBegun)
        {
            if (auto removed = pool_.remove(handle); removed.has_value())
            {
                retired_.push_back(Retired{std::move(*removed), framesBegun});
            }
        }

        // Destroys every kept value marked at or below finishedThrough.
        void freeFinished(const uint64_t finishedThrough)
        {
            std::erase_if(retired_, [finishedThrough](const Retired &entry) {
                return entry.framesBegun <= finishedThrough;
            });
        }

        // The number of values in the pool.
        [[nodiscard]] size_t live() const
        {
            return pool_.size();
        }

        // The number of values kept.
        [[nodiscard]] size_t retired() const
        {
            return retired_.size();
        }

        // Destroys the kept values, then the pool's.
        void clear()
        {
            retired_.clear();
            pool_ = {};
        }

    private:
        struct Retired
        {
            T value;
            uint64_t framesBegun;
        };

        HandlePool<Tag, T> pool_;
        std::vector<Retired> retired_;
    };
} // namespace ngen::rhi
