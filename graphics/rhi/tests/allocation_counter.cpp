// Spec: rhi-barriers. Behaviour changes go through it.
#include "allocation_counter.h"

#include <cstdlib>
#include <new>

#ifdef _WIN32
#include <malloc.h>
#endif

namespace
{
    thread_local bool counting = false;
    thread_local std::size_t counted = 0;

    void noteAllocation() noexcept
    {
        if (counting)
        {
            ++counted;
        }
    }

    void *allocate(const std::size_t size) noexcept
    {
        noteAllocation();
        return std::malloc(size == 0 ? 1 : size);
    }

    void *allocate(const std::size_t size, const std::align_val_t alignment) noexcept
    {
        noteAllocation();
        const std::size_t bytes = size == 0 ? 1 : size;
        const std::size_t wanted = static_cast<std::size_t>(alignment);
#ifdef _WIN32
        return _aligned_malloc(bytes, wanted);
#else
        // posix_memalign rather than std::aligned_alloc, which older Android and Apple systems lack. It takes no
        // alignment below a pointer's.
        void *memory = nullptr;
        if (posix_memalign(&memory, wanted < sizeof(void *) ? sizeof(void *) : wanted, bytes) != 0)
        {
            return nullptr;
        }
        return memory;
#endif
    }

    void releaseAligned(void *const memory) noexcept
    {
#ifdef _WIN32
        _aligned_free(memory);
#else
        std::free(memory);
#endif
    }

    // What the throwing forms of operator new do with a failed allocation.
    void *orThrow(void *const memory)
    {
        if (memory == nullptr)
        {
            throw std::bad_alloc();
        }
        return memory;
    }
} // namespace

AllocationCounting::AllocationCounting() noexcept
{
    counted = 0;
    counting = true;
}

AllocationCounting::~AllocationCounting()
{
    counting = false;
}

std::size_t AllocationCounting::count() const noexcept
{
    return counted;
}

// Every replaceable form, so that none reaches the library's own and goes uncounted or is freed by the wrong function.
void *operator new(const std::size_t size) { return orThrow(allocate(size)); }
void *operator new[](const std::size_t size) { return orThrow(allocate(size)); }
void *operator new(const std::size_t size, const std::align_val_t alignment)
{
    return orThrow(allocate(size, alignment));
}
void *operator new[](const std::size_t size, const std::align_val_t alignment)
{
    return orThrow(allocate(size, alignment));
}
void *operator new(const std::size_t size, const std::nothrow_t &) noexcept { return allocate(size); }
void *operator new[](const std::size_t size, const std::nothrow_t &) noexcept { return allocate(size); }
void *operator new(const std::size_t size, const std::align_val_t alignment, const std::nothrow_t &) noexcept
{
    return allocate(size, alignment);
}
void *operator new[](const std::size_t size, const std::align_val_t alignment, const std::nothrow_t &) noexcept
{
    return allocate(size, alignment);
}

void operator delete(void *const memory) noexcept { std::free(memory); }
void operator delete[](void *const memory) noexcept { std::free(memory); }
void operator delete(void *const memory, std::size_t) noexcept { std::free(memory); }
void operator delete[](void *const memory, std::size_t) noexcept { std::free(memory); }
void operator delete(void *const memory, const std::nothrow_t &) noexcept { std::free(memory); }
void operator delete[](void *const memory, const std::nothrow_t &) noexcept { std::free(memory); }
void operator delete(void *const memory, std::align_val_t) noexcept { releaseAligned(memory); }
void operator delete[](void *const memory, std::align_val_t) noexcept { releaseAligned(memory); }
void operator delete(void *const memory, std::size_t, std::align_val_t) noexcept { releaseAligned(memory); }
void operator delete[](void *const memory, std::size_t, std::align_val_t) noexcept { releaseAligned(memory); }
void operator delete(void *const memory, std::align_val_t, const std::nothrow_t &) noexcept { releaseAligned(memory); }
void operator delete[](void *const memory, std::align_val_t, const std::nothrow_t &) noexcept { releaseAligned(memory); }
