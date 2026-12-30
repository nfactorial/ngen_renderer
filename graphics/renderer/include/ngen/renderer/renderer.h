// Spec: renderer. Behaviour changes go through it.
#pragma once

#include <ngen/error.h>
#include <ngen/renderer/configuration.h>
#include <ngen/renderer/frame_constants.h>
#include <ngen/renderer/frame_hook.h>
#include <ngen/renderer/material.h>
#include <ngen/renderer/render_list.h>
#include <ngen/rhi/device.h>

#include <cstdint>
#include <expected>
#include <memory>
#include <optional>
#include <span>
#include <string_view>

namespace ngen::renderer
{
    enum class FrameResult
    {
        Presented,
        Skipped,
    };

    // An amount of each thing FrameBudget limits, under its name and counted as it counts it.
    struct FrameAmounts
    {
        uint32_t pushConstantBytes = 0;
        uint32_t renderLists = 0;
        uint32_t sprites = 0;
        uint32_t draws = 0;

        bool operator==(const FrameAmounts &) const = default;
    };

    // How much of the budget frames use: what the last render call was given, whether or not it drew, and the most of
    // each amount any call was given. All 0 before the first.
    struct FrameUsage
    {
        FrameAmounts last;
        FrameAmounts most;
    };

    struct FrameStorage;
    class FrameUniforms;
    class SpritePath;

    // Turns render lists into a frame on the device: one render graph pass per stage that has draw items, mesh items
    // or sprites, in stage order, each action's before the main stage list's. Uses the device it was created with, does
    // not own it, and must be destroyed before it. It owns the sprite shader and pipelines, the uniform buffer and bind
    // groups of the budget's render lists, the instance buffers of its sprites and its materials, created on the
    // device, and destroys them with itself. It also keeps the bind groups of the textures and samplers that sprites
    // were drawn with, at most the budget's sprites of them, each until the first frame with sprites after the game has
    // destroyed the texture, or until a new pair takes the place of the one drawn least recently.
    //
    // Everything a frame is worked out in is allocated when the renderer is created, at the size the budget and the
    // stages allow, so render allocates nothing on the heap in the renderer unless it returns an error or makes one of
    // those bind groups. What the frame hook allocates is the hook's.
    class Renderer
    {
    public:
        ~Renderer();
        Renderer(const Renderer &) = delete;
        Renderer &operator=(const Renderer &) = delete;
        Renderer(Renderer &&) noexcept;
        Renderer &operator=(Renderer &&) noexcept;

        // Validates the configuration first.
        [[nodiscard]] static std::expected<std::unique_ptr<Renderer>, ngen::Error> create(
            rhi::Device &device, RendererConfiguration configuration);

        // The texture stage list of that name.
        [[nodiscard]] std::optional<StageListId> stageList(std::string_view name) const;

        // The stage of that name in that list, the main one unless given.
        [[nodiscard]] std::optional<StageId> stage(std::string_view name, StageListId list = {}) const;

        // Calls the frame hook, draws the actions, in order, then `list`, the main stage list's request, and presents.
        // A later action or the main list can sample what an earlier action drew. The actions and the main list are at
        // most the budget's renderLists lists, and hold at most its sprites, and at most its draws of draw items and
        // mesh items, together.
        // The request is checked before the frame begins: a breach is InvalidArgument naming what is wrong, starting
        // `render: action <i>: ` for an action's, and leaves the renderer as usable as before. Whatever it returns,
        // frameConstants() is given back when it does, so a reference made there lasts for one render.
        [[nodiscard]] std::expected<FrameResult, ngen::Error> render(
            const RenderList &list, std::span<const RenderToTextureAction> actions = {});

        [[nodiscard]] const RendererConfiguration &configuration() const;

        // The memory for draw items' push constants, of the budget's pushConstantBytes. The game adds to it while it
        // fills the frame's lists.
        [[nodiscard]] FrameConstants &frameConstants();
        [[nodiscard]] const FrameConstants &frameConstants() const;

        [[nodiscard]] FrameUsage usage() const;

        // The materials made on the renderer's device, which a mesh item names. Made with frameGroupLayout() and
        // passGroupLayout() as their Frame and Pass layouts, and each stage list's target, and destroyed with the
        // renderer.
        [[nodiscard]] MaterialStore &materials();
        [[nodiscard]] const MaterialStore &materials() const;

        // Gives the renderer the hook every render first calls, in place of the one before it; null, as at first, is
        // none. The renderer owns it and destroys it before its materials.
        void setFrameHook(std::unique_ptr<FrameHook> hook);

        // The layout of the Frame group (`BindingSlot::Frame`) the renderer binds after every bindPipeline: {0:
        // UniformBuffer, 1: UniformBuffer}. Binding 0's block is 16 bytes holding a float4 `rotation` (a, b, c, d);
        // binding 1's is the light pool, `kLightPoolBytes` in `LightPoolData`'s layout, its light values in the
        // photometric units lighting.h gives, multiplied by the list's exposure, and the exposure in `ambient.a`. A
        // draw item's pipeline declares it at that slot and its vertex shader (set 0, binding 0) rotates its clip
        // position (x, y) to (a*x + b*y, c*x + d*y), so the main stage list is drawn pre-rotated to the swap chain's
        // transform. An action's rotation is the identity.
        [[nodiscard]] static rhi::BindGroupLayout frameGroupLayout();

        // The layout of the camera group (`BindingSlot::Pass`) the renderer binds after a mesh item's bindPipeline:
        // {0: UniformBuffer}, 144 bytes holding the stage camera's `view` then `projection`, each 16 floats in Matrix4
        // order, then the camera's world position as 4 floats. In Slang it is `[[vk::binding(0, 1)]]` holding
        // `column_major float4x4 view`, `column_major float4x4 projection`, then `float4 position`; a mesh's push
        // constants hold `column_major float4x4 world` then `LightSetData lights`, and its clip
        // position is mul(projection, mul(view, mul(world, position))), then rotated by the frame's rotation.
        [[nodiscard]] static rhi::BindGroupLayout passGroupLayout();

    private:
        Renderer(rhi::Device &device, RendererConfiguration configuration, std::unique_ptr<SpritePath> sprites,
                 std::unique_ptr<FrameUniforms> uniforms);

        // Declared before the materials so that move assignment, which goes in this order, destroys the old hook before
        // the old materials. The destructor, which goes in the reverse order, destroys it itself.
        std::unique_ptr<FrameHook> hook_;
        rhi::Device *device_;
        RendererConfiguration configuration_;
        std::unique_ptr<SpritePath> sprites_;
        std::unique_ptr<FrameUniforms> uniforms_;
        MaterialStore materials_;
        FrameConstants constants_;
        FrameUsage usage_;
        std::unique_ptr<FrameStorage> storage_;
    };
} // namespace ngen::renderer
