// Spec: frame-constants. Behaviour changes go through it.
#include <ngen/renderer/frame_constants.h>

#include <algorithm>
#include <string>
#include <utility>

namespace ngen::renderer
{
    FrameConstants::FrameConstants(const uint32_t capacity)
        : data_(std::make_unique<std::byte[]>(capacity)), capacity_(capacity)
    {
    }

    FrameConstants::FrameConstants(FrameConstants &&other) noexcept
        : data_(std::move(other.data_)),
          capacity_(std::exchange(other.capacity_, 0)),
          used_(std::exchange(other.used_, 0)),
          usedLastFrame_(std::exchange(other.usedLastFrame_, 0)),
          mostUsed_(std::exchange(other.mostUsed_, 0)),
          frame_(other.frame_)
    {
    }

    FrameConstants &FrameConstants::operator=(FrameConstants &&other) noexcept
    {
        if (this != &other)
        {
            data_ = std::move(other.data_);
            capacity_ = std::exchange(other.capacity_, 0);
            used_ = std::exchange(other.used_, 0);
            usedLastFrame_ = std::exchange(other.usedLastFrame_, 0);
            mostUsed_ = std::exchange(other.mostUsed_, 0);
            frame_ = other.frame_;
        }
        return *this;
    }

    std::expected<ConstantsRef, ngen::Error> FrameConstants::add(const std::span<const std::byte> bytes)
    {
        // Compared with what is left, which cannot underflow, so that no size can overflow the check.
        if (bytes.size() > capacity() - used_)
        {
            return std::unexpected(ngen::makeError(
                ngen::ErrorCode::InvalidArgument,
                "FrameConstants::add: no room for " + std::to_string(bytes.size()) + " bytes, with " +
                    std::to_string(used_) + " in use of a capacity of " + std::to_string(capacity())));
        }

        const ConstantsRef ref{.offset = used_, .size = static_cast<uint32_t>(bytes.size()), .frame = frame_};
        std::ranges::copy(bytes, data_.get() + used_);
        used_ += ref.size;
        mostUsed_ = std::max(mostUsed_, used_);
        return ref;
    }

    std::optional<std::span<const std::byte>> FrameConstants::bytes(const ConstantsRef ref) const
    {
        if (ref.size == 0)
        {
            return std::span<const std::byte>{};
        }
        if (ref.frame != frame_ || ref.offset > used_ || ref.size > used_ - ref.offset)
        {
            return std::nullopt;
        }
        return std::span<const std::byte>(data_.get() + ref.offset, ref.size);
    }

    void FrameConstants::nextFrame()
    {
        usedLastFrame_ = std::exchange(used_, 0);
        ++frame_;
    }

    uint32_t FrameConstants::capacity() const
    {
        return capacity_;
    }

    uint32_t FrameConstants::used() const
    {
        return used_;
    }

    uint32_t FrameConstants::usedLastFrame() const
    {
        return usedLastFrame_;
    }

    uint32_t FrameConstants::mostUsed() const
    {
        return mostUsed_;
    }
} // namespace ngen::renderer
