// Spec: tone-mapper. Behaviour changes go through it.
#pragma once

#include <ngen/error.h>
#include <ngen/renderer/frame_constants.h>
#include <ngen/renderer/render_list.h>
#include <ngen/rhi/descriptions.h>
#include <ngen/rhi/device.h>
#include <ngen/rhi/handle.h>

#include <array>
#include <expected>
#include <memory>
#include <vector>

namespace ngen::renderer
{
    // Turns a high-dynamic-range texture, already exposed, into colours a display can show: a fitted ACES filmic curve,
    // sRGB encoded in the shader. It owns the shader, pipeline and sampler, and gives the draw items that use them; the
    // renderer draws it only through the items a game adds. Uses the device it was created with, does not own it, and
    // must be destroyed before it. A moved-from one owns nothing and can only be destroyed or assigned to.
    class ToneMapper
    {
    public:
        ~ToneMapper();
        ToneMapper(const ToneMapper &) = delete;
        ToneMapper &operator=(const ToneMapper &) = delete;
        ToneMapper(ToneMapper &&) noexcept;
        ToneMapper &operator=(ToneMapper &&) noexcept;

        // `targets` are those of every stage list its items are drawn in. A TextureTarget of R8G8B8A8Srgb is
        // InvalidArgument, because it would encode the output a second time.
        [[nodiscard]] static std::expected<ToneMapper, ngen::Error> create(
            rhi::Device &device, std::vector<rhi::PipelineTarget> targets = {rhi::SwapChainTarget{}});

        // A group naming `source` and the sampler, for item. The caller owns it: it destroys it, and makes another
        // when it remakes the texture.
        [[nodiscard]] std::expected<rhi::BindGroupHandle, ngen::Error> createGroup(rhi::TextureHandle source) const;

        // The draw of the texture of a group from createGroup over `area` of the target, in a stage without depth:
        // `area` is the x and y of its top-left corner, then its width and height, as fractions of the target's from
        // its top left. When drawing to the window, `area` is in the window's own orientation, whatever the swap
        // chain's rotation. `constants` is the renderer's frameConstants(), so the item lasts for one render. The only
        // error is FrameConstants::add's.
        [[nodiscard]] std::expected<DrawItem, ngen::Error> item(
            StageId stage, rhi::BindGroupHandle source, FrameConstants &constants,
            const std::array<float, 4> &area = {0, 0, 1, 1}) const;

    private:
        struct Impl;

        explicit ToneMapper(std::unique_ptr<Impl> impl);

        std::unique_ptr<Impl> impl_;
    };
} // namespace ngen::renderer
