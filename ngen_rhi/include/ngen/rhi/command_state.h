// Spec: rhi-command-state. Behaviour changes go through it.
#pragma once

#include <ngen/error.h>
#include <ngen/rhi/binding_state.h>
#include <ngen/rhi/descriptions.h>

#include <cstdint>
#include <expected>
#include <optional>
#include <span>
#include <vector>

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

        // What ending a frame did: the error for a pass left open (the command list sends its message), the swap chain
        // image's move to Present, absent when it was already there, and each live texture's move back to ShaderRead, in
        // the order the textures first left it. textures views the command state's own storage, reused every frame and
        // valid until its next endFrame.
        struct FrameEnd
        {
            std::optional<ngen::Error> openPass;
            std::optional<Barrier> present;
            std::span<const Barrier> textures;
        };

        // A new frame: recording, no pass open, the swap chain image and depth image Undefined, every texture in
        // ShaderRead, and bindings().beginFrame().
        void beginFrame();

        // Fails with "<command> called after endFrame" when no frame is recording, then, with inPass, with
        // "<command>: called outside beginRendering and endRendering" when no pass is open.
        [[nodiscard]] std::expected<void, ngen::Error> require(const char *command, bool inPass) const;

        // The state tracked for the target. A TestImage, which has no image behind it, and a texture that is null, stale
        // or no render target have none.
        [[nodiscard]] std::expected<ResourceState, ngen::Error> state(const BarrierTarget &target,
                                                                      const ResourceLiveness &resources) const;

        // barrier's rules, in this order: recording, no pass open, a tracked target, for a texture states its format
        // takes, then validate(Barrier, trackedState). On success the target's state is `after`.
        [[nodiscard]] std::expected<void, ngen::Error> barrier(const Barrier &barrier,
                                                               const ResourceLiveness &resources);

        // beginRendering's rules, in this order: recording, no pass open, a valid depth target when one is given, then
        // the textures': each live, a render target and of the format its use needs, colour first, both targets
        // textures or neither, and the two of one size and sample count. Returns what the pass draws to and the
        // transitions it makes for itself, without making them, so a command list that cannot begin the pass for a
        // reason of its own leaves every state as it was by not calling beginRendering.
        [[nodiscard]] std::expected<PassBegin, ngen::Error> checkBeginRendering(const ColorTarget &target,
                                                                                const DepthTarget *depth,
                                                                                const ResourceLiveness &resources) const;

        // Makes the transitions checkBeginRendering returned, opens the pass and calls bindings().beginPass with its
        // target.
        void beginRendering(const PassBegin &pass);

        // endRendering's rules: recording, then a pass open. On success the pass is closed.
        [[nodiscard]] std::expected<void, ngen::Error> endRendering();

        // setScissor's rules: recording, then x and y not negative.
        [[nodiscard]] std::expected<void, ngen::Error> setScissor(int32_t x, int32_t y) const;

        // bindings().bindGroup's rules, once every live render target texture the group names is in ShaderRead.
        [[nodiscard]] std::expected<void, ngen::Error> bindGroup(BindingSlot slot, const BindGroupDescription *group,
                                                                 const ResourceLiveness &resources);

        // Ends the frame: closes a pass left open, moves the swap chain image to Present unless it is there and each
        // live texture back to ShaderRead, and ends recording. A destroyed texture is left as it is, because nothing can
        // use it again. Called only while recording.
        [[nodiscard]] FrameEnd endFrame(const ResourceLiveness &resources);

        // Ends the frame with no error and no transition, closing any open pass, for a frame whose end fails.
        void abandonFrame();

        [[nodiscard]] BindingState &bindings();
        [[nodiscard]] const BindingState &bindings() const;

    private:
        struct MovedTarget
        {
            BarrierTarget target;
            ResourceState state;
        };

        // The target's entry in moved_; null for one no barrier has moved in this frame.
        [[nodiscard]] const MovedTarget *findMoved(const BarrierTarget &target) const;

        // The move that takes a tracked target to the state; none when it is already there.
        [[nodiscard]] std::optional<Barrier> moveTo(const BarrierTarget &target, ResourceState state,
                                                    const ResourceLiveness &resources) const;

        // Moves a tracked target to the barrier's `after`.
        void apply(const Barrier &barrier);

        bool recording_ = false;
        bool rendering_ = false;
        // The targets moved in this frame, in the order each was first moved. Every other is in the state it begins a
        // frame in.
        std::vector<MovedTarget> moved_;
        // What FrameEnd::textures views, kept so its storage is reused from frame to frame.
        std::vector<Barrier> endTextures_;
        BindingState bindings_;
    };
} // namespace ngen::rhi
