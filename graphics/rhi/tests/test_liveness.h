// Spec: rhi-binding-state, rhi-command-state. Behaviour changes go through them.
#pragma once

#include <ngen/rhi/binding_state.h>
#include <ngen/rhi/descriptions.h>
#include <ngen/rhi/handle.h>

#include <algorithm>
#include <cstdint>
#include <optional>
#include <utility>
#include <vector>

namespace ngen::rhi::test_support
{
    // Every handle is live except those named dead. A texture has the description it was made from by makeTexture or
    // addTexture, or else that of an ordinary 1 x 1 texture.
    class TestLiveness final : public ResourceLiveness
    {
    public:
        [[nodiscard]] bool isLive(const BufferHandle buffer) const override
        {
            return !contains(deadBuffers, buffer);
        }

        [[nodiscard]] bool isLive(const TextureHandle texture) const override
        {
            return !contains(deadTextures, texture);
        }

        [[nodiscard]] bool isLive(const SamplerHandle sampler) const override
        {
            return !contains(deadSamplers, sampler);
        }

        [[nodiscard]] std::optional<TextureDescription> textureDescription(const TextureHandle texture) const override
        {
            if (texture.isNull() || !isLive(texture))
            {
                return std::nullopt;
            }
            const auto made = std::ranges::find(made_, texture, &std::pair<TextureHandle, TextureDescription>::first);
            return made != made_.end() ? made->second : TextureDescription{1, 1};
        }

        // A handle of its own for a texture of the description.
        [[nodiscard]] TextureHandle makeTexture(const TextureDescription &description)
        {
            const TextureHandle texture{100 + static_cast<uint32_t>(made_.size()), 1};
            addTexture(texture, description);
            return texture;
        }

        // For a test that chooses the handle.
        void addTexture(const TextureHandle texture, const TextureDescription &description)
        {
            made_.emplace_back(texture, description);
        }

        std::vector<BufferHandle> deadBuffers;
        std::vector<TextureHandle> deadTextures;
        std::vector<SamplerHandle> deadSamplers;

    private:
        template <typename Tag>
        static bool contains(const std::vector<Handle<Tag>> &handles, const Handle<Tag> handle)
        {
            return std::ranges::find(handles, handle) != handles.end();
        }

        std::vector<std::pair<TextureHandle, TextureDescription>> made_;
    };
} // namespace ngen::rhi::test_support
