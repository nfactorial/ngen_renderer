// Spec: rhi-command-state. Behaviour changes go through it.
#include <ngen/rhi/command_state.h>

#include <string>
#include <utility>
#include <variant>

namespace ngen::rhi
{
    namespace
    {
        std::unexpected<ngen::Error> invalid(std::string message)
        {
            return std::unexpected(ngen::makeError(ngen::ErrorCode::InvalidArgument, std::move(message)));
        }
    } // namespace

    void CommandState::beginFrame()
    {
        recording_ = true;
        rendering_ = false;
        // The images keep no record of earlier frames: whatever they hold may be discarded.
        swapChainImage_ = ResourceState::Undefined;
        swapChainDepth_ = ResourceState::Undefined;
        bindings_.beginFrame();
    }

    std::expected<void, ngen::Error> CommandState::require(const char *const command, const bool inPass) const
    {
        if (!recording_)
        {
            return invalid(std::string(command) + " called after endFrame");
        }
        if (inPass && !rendering_)
        {
            return invalid(std::string(command) + ": called outside beginRendering and endRendering");
        }
        return {};
    }

    std::expected<ResourceState, ngen::Error> CommandState::state(const BarrierTarget &target) const
    {
        const TrackedState member = tracked(target);
        if (member == nullptr)
        {
            return invalid("barrier: a TestImage is a test-only target with no image behind it");
        }
        return this->*member;
    }

    std::expected<void, ngen::Error> CommandState::barrier(const Barrier &barrier)
    {
        if (auto recording = require("barrier", false); !recording)
        {
            return recording;
        }
        // A barrier inside a pass would need the GPU pass to declare a dependency on itself.
        if (rendering_)
        {
            return invalid("barrier: called inside beginRendering and endRendering");
        }
        // Rejected before any tracking, so a TestImage leaves every tracked state alone.
        const auto trackedState = state(barrier.target);
        if (!trackedState)
        {
            return std::unexpected(trackedState.error());
        }
        if (auto valid = validate(barrier, *trackedState); !valid)
        {
            return valid;
        }
        apply(barrier);
        return {};
    }

    std::expected<CommandState::PassBegin, ngen::Error> CommandState::checkBeginRendering(
        const DepthTarget *const depth) const
    {
        if (auto recording = require("beginRendering", false); !recording)
        {
            return std::unexpected(std::move(recording.error()));
        }
        if (rendering_)
        {
            return invalid("beginRendering: already rendering");
        }
        if (depth != nullptr)
        {
            if (const auto valid = validate(*depth); !valid)
            {
                return invalid("beginRendering: " + valid.error().message);
            }
        }

        PassBegin pass;
        pass.target = PassTarget{SwapChainTarget{}, depth != nullptr};
        if (swapChainImage_ != ResourceState::ColorAttachment)
        {
            pass.color = Barrier{SwapChainImage{}, swapChainImage_, ResourceState::ColorAttachment};
        }
        if (depth != nullptr && swapChainDepth_ != ResourceState::DepthAttachment)
        {
            pass.depth = Barrier{SwapChainDepth{}, swapChainDepth_, ResourceState::DepthAttachment};
        }
        return pass;
    }

    void CommandState::beginRendering(const PassBegin &pass)
    {
        if (pass.color)
        {
            apply(*pass.color);
        }
        if (pass.depth)
        {
            apply(*pass.depth);
        }
        rendering_ = true;
        bindings_.beginPass(pass.target);
    }

    std::expected<void, ngen::Error> CommandState::endRendering()
    {
        if (auto recording = require("endRendering", false); !recording)
        {
            return recording;
        }
        if (!rendering_)
        {
            return invalid("endRendering: not rendering");
        }
        rendering_ = false;
        return {};
    }

    std::expected<void, ngen::Error> CommandState::setScissor(const int32_t x, const int32_t y) const
    {
        if (auto recording = require("setScissor", false); !recording)
        {
            return recording;
        }
        // A GPU scissor's offset is 0 or more (Vulkan requires it).
        if (x < 0 || y < 0)
        {
            return invalid("setScissor: x and y must not be negative");
        }
        return {};
    }

    CommandState::FrameEnd CommandState::endFrame()
    {
        FrameEnd end;
        if (rendering_)
        {
            end.openPass = ngen::makeError(ngen::ErrorCode::InvalidArgument,
                                           "endFrame: beginRendering has no matching endRendering");
            rendering_ = false;
        }
        // Presenting needs the image in Present; in a frame that drew nothing it moves there from Undefined.
        if (swapChainImage_ != ResourceState::Present)
        {
            end.present = Barrier{SwapChainImage{}, swapChainImage_, ResourceState::Present};
            apply(*end.present);
        }
        recording_ = false;
        return end;
    }

    void CommandState::abandonFrame()
    {
        rendering_ = false;
        recording_ = false;
    }

    BindingState &CommandState::bindings()
    {
        return bindings_;
    }

    const BindingState &CommandState::bindings() const
    {
        return bindings_;
    }

    CommandState::TrackedState CommandState::tracked(const BarrierTarget &target)
    {
        return std::visit([](const auto &alternative) { return trackedAlternative(alternative); }, target);
    }

    CommandState::TrackedState CommandState::trackedAlternative(const SwapChainImage &)
    {
        return &CommandState::swapChainImage_;
    }

    CommandState::TrackedState CommandState::trackedAlternative(const SwapChainDepth &)
    {
        return &CommandState::swapChainDepth_;
    }

    CommandState::TrackedState CommandState::trackedAlternative(const TestImage &)
    {
        return nullptr;
    }

    void CommandState::apply(const Barrier &barrier)
    {
        // Only a tracked target gets here: barrier() rejects any other, and every transition CommandState makes
        // itself is on the swap chain image or the depth image.
        this->*tracked(barrier.target) = barrier.after;
    }
} // namespace ngen::rhi
