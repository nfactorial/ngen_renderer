// Spec: rhi-barriers. Behaviour changes go through it.
#pragma once

#include <cstddef>

// Counts the heap allocations of a test program that links ngen_allocation_counter, which replaces the global operator
// new and delete. Nothing is counted except on a thread that is counting.

// Counts what this thread allocates for as long as it lives. A thread has at most one at a time.
class AllocationCounting
{
public:
    AllocationCounting() noexcept;
    ~AllocationCounting();
    AllocationCounting(const AllocationCounting &) = delete;
    AllocationCounting &operator=(const AllocationCounting &) = delete;

    [[nodiscard]] std::size_t count() const noexcept;
};

// The number of allocations `work` makes on the calling thread.
template <typename Work>
[[nodiscard]] std::size_t allocationsDuring(Work &&work)
{
    const AllocationCounting counting;
    work();
    return counting.count();
}
