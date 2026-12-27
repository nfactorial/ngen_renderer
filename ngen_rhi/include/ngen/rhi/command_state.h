// Spec: rhi-command-state. Behaviour changes go through it.
#pragma once

#include <ngen/error.h>
#include <ngen/rhi/binding_state.h>
#include <ngen/rhi/descriptions.h>

#include <cstdint>
#include <expected>
#include <optional>

namespace ngen::rhi
{
    // What a command list tracks across one frame, and every CommandList rule about it, for every command list to
    // share: whether a frame is recording and a pass is open, each barrier target's tracked state, the transitions
    // beginRendering and endFrame make, the scissor rule and the BindingState.
    //
    // Each method checks a command's rules and, on success, updates the state. A check that fails returns
    // InvalidArgument and changes nothing; the command list then skips the command and sends the error's message to
    // its sink, so every command list sends the same text.
    class CommandState
    {
    public:
        // What a pass draws to, and the transitions it makes for itself, colour first: each is present only when its
        // image is not already in its attachment state.
        struct PassBegin
        {
            PassTarget target;
            std::optional<Barrier> color;
            std::optional<Barrier> depth;
        };

        // What ending a frame did: the error for a pass left open (the command list sends its message), and the
        // swap chain image's move to Present, absent when it was already there.
        struct FrameEnd
        {
            std::optional<ngen::Error> openPass;
            std::optional<Barrier> present;
        };

        // A new frame: recording, no pass open, every tracked target Undefined, and bindings().beginFrame().
        void beginFrame();

        // Fails with "<command> called after endFrame" when no frame is recording, then, with inPass, with
        // "<command>: called outside beginRendering and endRendering" when no pass is open.
        [[nodiscard]] std::expected<void, ngen::Error> require(const char *command, bool inPass) const;

        // The state tracked for the target. A TestImage has no image behind it, so it has no tracked state.
        [[nodiscard]] std::expected<ResourceState, ngen::Error> state(const BarrierTarget &target) const;

        // barrier's rules, in this order: recording, no pass open, a tracked target, then validate(Barrier,
        // trackedState). On success the target's state is `after`.
        [[nodiscard]] std::expected<void, ngen::Error> barrier(const Barrier &barrier);

        // beginRendering's rules: recording, no pass open, and a valid depth target when one is given. Returns what the
        // pass draws to and the transitions it makes for itself, without making them, so a command list that cannot
        // begin the pass for a reason of its own leaves every state as it was by not calling beginRendering.
        [[nodiscard]] std::expected<PassBegin, ngen::Error> checkBeginRendering(const DepthTarget *depth) const;

        // Makes the transitions checkBeginRendering returned, opens the pass and calls bindings().beginPass with its
        // target.
        void beginRendering(const PassBegin &pass);

        // endRendering's rules: recording, then a pass open. On success the pass is closed.
        [[nodiscard]] std::expected<void, ngen::Error> endRendering();

        // setScissor's rules: recording, then x and y not negative.
        [[nodiscard]] std::expected<void, ngen::Error> setScissor(int32_t x, int32_t y) const;

        // Ends the frame: closes a pass left open, moves the swap chain image to Present unless it is there, and
        // ends recording. Called only while recording.
        [[nodiscard]] FrameEnd endFrame();

        // Ends the frame with no error and no transition, closing any open pass, for a frame whose end fails.
        void abandonFrame();

        [[nodiscard]] BindingState &bindings();
        [[nodiscard]] const BindingState &bindings() const;

    private:
        // The member holding a target's tracked state, so one lookup serves reading and writing it.
        using TrackedState = ResourceState CommandState::*;

        // The member for the target; null for a target with no tracked state. One overload of trackedAlternative
        // per BarrierTarget alternative, named apart from this entry point so a target added later has no viable
        // overload and fails to compile here.
        [[nodiscard]] static TrackedState tracked(const BarrierTarget &target);
        [[nodiscard]] static TrackedState trackedAlternative(const SwapChainImage &);
        [[nodiscard]] static TrackedState trackedAlternative(const SwapChainDepth &);
        [[nodiscard]] static TrackedState trackedAlternative(const TestImage &);

        // Moves a tracked target to the barrier's `after`.
        void apply(const Barrier &barrier);

        bool recording_ = false;
        bool rendering_ = false;
        ResourceState swapChainImage_ = ResourceState::Undefined;
        ResourceState swapChainDepth_ = ResourceState::Undefined;
        BindingState bindings_;
    };
} // namespace ngen::rhi
