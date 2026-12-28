// Spec: rhi-command-state. Behaviour changes go through it.
#include <ngen/rhi/command_state.h>

#include <algorithm>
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

        // The state a target begins every frame in, or why it has no tracked state. One overload per BarrierTarget
        // alternative, so a target added later has no viable overload and fails to compile where they are visited.
        std::expected<ResourceState, ngen::Error> initialState(const SwapChainImage &, const ResourceLiveness &)
        {
            // The swap chain's images keep no record of earlier frames: whatever they hold may be discarded.
            return ResourceState::Undefined;
        }

        std::expected<ResourceState, ngen::Error> initialState(const SwapChainDepth &, const ResourceLiveness &)
        {
            return ResourceState::Undefined;
        }

        std::expected<ResourceState, ngen::Error> initialState(const TextureHandle &texture,
                                                               const ResourceLiveness &resources)
        {
            const auto description = resources.textureDescription(texture);
            if (!description)
            {
                return invalid("barrier: the texture handle is null or stale");
            }
            if (!description->renderTarget)
            {
                return invalid("barrier: the texture is not a render target");
            }
            return ResourceState::ShaderRead;
        }

        std::expected<ResourceState, ngen::Error> initialState(const TestImage &, const ResourceLiveness &)
        {
            return invalid("barrier: a TestImage is a test-only target with no image behind it");
        }

        // The texture a pass's target names, which must be a live render target that is a Depth one or not, as `depth`
        // says. `target` is what a message calls the pass's target.
        std::expected<TextureDescription, ngen::Error> drawnTexture(const TextureHandle texture, const bool depth,
                                                                    const std::string &target,
                                                                    const ResourceLiveness &resources)
        {
            const auto description = resources.textureDescription(texture);
            if (!description)
            {
                return invalid("beginRendering: the " + target + " target's texture handle is stale");
            }
            if (!description->renderTarget)
            {
                return invalid("beginRendering: the " + target + " target's texture is not a render target");
            }
            if ((description->format == TextureFormat::Depth) != depth)
            {
                return invalid("beginRendering: the " + target + " target's texture is " +
                               (depth ? "not a Depth texture" : "a Depth texture"));
            }
            return *description;
        }

        std::string sizeAndSamples(const TextureDescription &texture)
        {
            return std::to_string(texture.width) + " x " + std::to_string(texture.height) + " with sampleCount " +
                   std::to_string(texture.sampleCount);
        }

        // What a pass to the targets draws to, or which of the rules about their textures they break.
        std::expected<PassTarget, ngen::Error> passTarget(const ColorTarget &target, const DepthTarget *const depth,
                                                          const ResourceLiveness &resources)
        {
            const bool toTexture = !target.texture.isNull();
            const bool depthToTexture = depth != nullptr && !depth->texture.isNull();
            PassTarget pass{SwapChainTarget{}, depth != nullptr};
            TextureDescription colorTexture{};
            if (toTexture)
            {
                auto found = drawnTexture(target.texture, false, "colour", resources);
                if (!found)
                {
                    return std::unexpected(std::move(found.error()));
                }
                colorTexture = *found;
                pass.color = TextureTarget{colorTexture.format, colorTexture.sampleCount};
            }
            TextureDescription depthTexture{};
            if (depthToTexture)
            {
                auto found = drawnTexture(depth->texture, true, "depth", resources);
                if (!found)
                {
                    return std::unexpected(std::move(found.error()));
                }
                depthTexture = *found;
            }
            if (depth == nullptr)
            {
                return pass;
            }
            if (toTexture != depthToTexture)
            {
                return invalid(toTexture ? "beginRendering: the colour target is a texture, but the depth target is "
                                           "the swap chain's depth image"
                                         : "beginRendering: the depth target is a texture, but the colour target is "
                                           "the swap chain image");
            }
            if (colorTexture.width != depthTexture.width || colorTexture.height != depthTexture.height ||
                colorTexture.sampleCount != depthTexture.sampleCount)
            {
                return invalid("beginRendering: the colour target's texture is " + sizeAndSamples(colorTexture) +
                               ", but the depth target's is " + sizeAndSamples(depthTexture));
            }
            return pass;
        }
    } // namespace

    void CommandState::beginFrame()
    {
        recording_ = true;
        rendering_ = false;
        moved_.clear();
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

    std::expected<ResourceState, ngen::Error> CommandState::state(const BarrierTarget &target,
                                                                  const ResourceLiveness &resources) const
    {
        auto initial = std::visit(
            [&resources](const auto &alternative) { return initialState(alternative, resources); }, target);
        // A target with no tracked state gives its error even if it was moved: a texture may since have been destroyed.
        const MovedTarget *const moved = findMoved(target);
        if (!initial || moved == nullptr)
        {
            return initial;
        }
        return moved->state;
    }

    std::expected<void, ngen::Error> CommandState::barrier(const Barrier &barrier, const ResourceLiveness &resources)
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
        const auto trackedState = state(barrier.target, resources);
        if (!trackedState)
        {
            return std::unexpected(trackedState.error());
        }
        if (const TextureHandle *const texture = std::get_if<TextureHandle>(&barrier.target); texture != nullptr)
        {
            const bool depth = resources.textureDescription(*texture)->format == TextureFormat::Depth;
            const ResourceState refused = depth ? ResourceState::ColorAttachment : ResourceState::DepthAttachment;
            if (barrier.before == refused || barrier.after == refused)
            {
                return invalid(depth ? "barrier: a Depth render target texture never takes the state ColorAttachment"
                                     : "barrier: a colour render target texture never takes the state DepthAttachment");
            }
        }
        if (auto valid = validate(barrier, *trackedState); !valid)
        {
            return valid;
        }
        apply(barrier);
        return {};
    }

    std::expected<CommandState::PassBegin, ngen::Error> CommandState::checkBeginRendering(
        const ColorTarget &target, const DepthTarget *const depth, const ResourceLiveness &resources) const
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

        const auto drawnTo = passTarget(target, depth, resources);
        if (!drawnTo)
        {
            return std::unexpected(drawnTo.error());
        }

        PassBegin pass;
        pass.target = *drawnTo;
        pass.color = moveTo(target.texture.isNull() ? BarrierTarget(SwapChainImage{}) : BarrierTarget(target.texture),
                            ResourceState::ColorAttachment, resources);
        if (depth != nullptr)
        {
            pass.depth =
                moveTo(depth->texture.isNull() ? BarrierTarget(SwapChainDepth{}) : BarrierTarget(depth->texture),
                       ResourceState::DepthAttachment, resources);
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

    std::expected<void, ngen::Error> CommandState::bindGroup(const BindingSlot slot,
                                                             const BindGroupDescription *const group,
                                                             const ResourceLiveness &resources)
    {
        if (group != nullptr)
        {
            for (const BindGroupEntry &entry : group->entries)
            {
                const TextureHandle *const texture = std::get_if<TextureHandle>(&entry.resource);
                if (texture == nullptr)
                {
                    continue;
                }
                // Only a render target is ever moved. A destroyed one is refused below, as any destroyed resource is.
                const MovedTarget *const moved = findMoved(*texture);
                if (moved != nullptr && moved->state != ResourceState::ShaderRead && resources.isLive(*texture))
                {
                    return invalid("bindGroup: binding " + std::to_string(entry.binding) +
                                   "'s texture is drawn to in this frame and not back in ShaderRead");
                }
            }
        }
        return bindings_.bindGroup(slot, group, resources);
    }

    CommandState::FrameEnd CommandState::endFrame(const ResourceLiveness &resources)
    {
        FrameEnd end;
        if (rendering_)
        {
            end.openPass = ngen::makeError(ngen::ErrorCode::InvalidArgument,
                                           "endFrame: beginRendering has no matching endRendering");
            rendering_ = false;
        }
        // Presenting needs the image in Present; in a frame that drew nothing it moves there from Undefined.
        end.present = moveTo(SwapChainImage{}, ResourceState::Present, resources);
        if (end.present)
        {
            apply(*end.present);
        }
        // The next frame may sample any texture with no barrier.
        endTextures_.clear();
        for (MovedTarget &moved : moved_)
        {
            const TextureHandle *const texture = std::get_if<TextureHandle>(&moved.target);
            if (texture != nullptr && moved.state != ResourceState::ShaderRead && resources.isLive(*texture))
            {
                endTextures_.push_back(Barrier{*texture, moved.state, ResourceState::ShaderRead});
                moved.state = ResourceState::ShaderRead;
            }
        }
        end.textures = endTextures_;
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

    const CommandState::MovedTarget *CommandState::findMoved(const BarrierTarget &target) const
    {
        const auto found = std::ranges::find(moved_, target, &MovedTarget::target);
        return found != moved_.end() ? &*found : nullptr;
    }

    std::optional<Barrier> CommandState::moveTo(const BarrierTarget &target, const ResourceState state,
                                                const ResourceLiveness &resources) const
    {
        const ResourceState current = *this->state(target, resources);
        return current != state ? std::optional(Barrier{target, current, state}) : std::nullopt;
    }

    void CommandState::apply(const Barrier &barrier)
    {
        // Only a tracked target gets here: barrier() rejects any other, and so does checkBeginRendering.
        const auto found = std::ranges::find(moved_, barrier.target, &MovedTarget::target);
        if (found != moved_.end())
        {
            found->state = barrier.after;
        }
        else
        {
            moved_.push_back(MovedTarget{barrier.target, barrier.after});
        }
    }
} // namespace ngen::rhi
