// Spec: frame-constants. Behaviour changes go through it.
#pragma once

#include <ngen/error.h>

#include <cstddef>
#include <cstdint>
#include <expected>
#include <memory>
#include <optional>
#include <span>

namespace ngen::renderer
{
    // Where bytes copied into FrameConstants are, and in which frame. A `size` of 0 is no constants. A reference is
    // valid only with the FrameConstants that made it: one made by another is not detected.
    struct ConstantsRef
    {
        uint32_t offset = 0;
        uint32_t size = 0;
        uint32_t frame = 0;

        bool operator==(const ConstantsRef &) const = default;
    };

    // The constant bytes one frame's draws need, in memory of a fixed capacity. Bytes are copied in one after another
    // and all given back together by nextFrame. Only the constructor and a call that returns an error allocate.
    class FrameConstants
    {
    public:
        // The capacity is in bytes; 0 holds nothing.
        explicit FrameConstants(uint32_t capacity);

        FrameConstants(const FrameConstants &) = delete;
        FrameConstants &operator=(const FrameConstants &) = delete;
        // The source is left with a capacity of 0 and nothing in use.
        FrameConstants(FrameConstants &&other) noexcept;
        FrameConstants &operator=(FrameConstants &&other) noexcept;
        ~FrameConstants() = default;

        // Copies the bytes in after those already there. Bytes that do not fit in what is left are InvalidArgument,
        // and nothing changes. No bytes use nothing and always succeed.
        [[nodiscard]] std::expected<ConstantsRef, ngen::Error> add(std::span<const std::byte> bytes);

        // What the reference names, valid until nextFrame. No value for a reference made in another frame, or whose
        // range ends past what is in use; a reference of size 0 is an empty span in any frame.
        [[nodiscard]] std::optional<std::span<const std::byte>> bytes(ConstantsRef ref) const;

        // Gives everything back, so earlier references name nothing.
        void nextFrame();

        [[nodiscard]] uint32_t capacity() const;
        // In this frame so far.
        [[nodiscard]] uint32_t used() const;
        [[nodiscard]] uint32_t usedLastFrame() const;
        // In any frame, this one included.
        [[nodiscard]] uint32_t mostUsed() const;

    private:
        std::unique_ptr<std::byte[]> data_;
        uint32_t capacity_ = 0;
        uint32_t used_ = 0;
        uint32_t usedLastFrame_ = 0;
        uint32_t mostUsed_ = 0;
        // Starts above 0, so a reference filled in by hand with a size is not taken for one of the first frame.
        uint32_t frame_ = 1;
    };
} // namespace ngen::renderer
