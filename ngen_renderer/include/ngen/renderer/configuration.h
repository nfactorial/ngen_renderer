// Spec: renderer. Behaviour changes go through it.
#pragma once

#include <ngen/error.h>
#include <ngen/rhi/descriptions.h>

#include <array>
#include <cstdint>
#include <expected>
#include <string>
#include <vector>

namespace ngen::renderer
{
    enum class LightingPath
    {
        Forward,
    };

    // A stage list of the configuration; 0 is the main one, `stages`.
    struct StageListId
    {
        uint32_t index = 0;

        friend bool operator==(const StageListId &, const StageListId &) = default;
    };

    // A stage with `depth` draws with its target's depth image.
    struct StageDescription
    {
        std::string name;
        bool depth = false;
    };

    // Shadow, Opaque, Transparent, PostProcess and UI, in that order, none with depth.
    std::vector<StageDescription> defaultStages();

    // A stage list that draws to textures of `target`'s format and sample count. An action gives the textures.
    struct TextureStageList
    {
        std::string name;
        rhi::TextureTarget target;
        std::vector<StageDescription> stages = defaultStages();
        std::array<float, 4> clearColor = {0, 0, 0, 1};
    };

    // What one frame may use. The renderer allocates it when it is created and never exceeds or grows it: a request
    // over it is an error. State a healthy size with room to spare, not the most your game was seen to use, because
    // players reach frames that testing did not. The defaults are such a size for a smaller game, and
    // Renderer::usage() shows how much of a budget is left over.
    struct FrameBudget
    {
        uint32_t pushConstantBytes = 65536; // of draw items' push constants
        uint32_t renderLists = 16;          // the main one and one for each action, drawn or empty; at least 1
        uint32_t sprites = 1024;            // over all of the frame's render lists; 0 for a game that draws none
        uint32_t draws = 4096;              // draw items and mesh items together, over all of the frame's render
                                            // lists; 0 for a game that draws only sprites

        bool operator==(const FrameBudget &) const = default;
    };

    // The fixed description of a renderer: its lighting path, its main stages, in order, and its stage lists that draw
    // to textures. `stages` and `clearColor` are the main stage list's, and `textureLists[i]` is `StageListId{i + 1}`.
    struct RendererConfiguration
    {
        LightingPath lighting = LightingPath::Forward;
        std::vector<StageDescription> stages = defaultStages();
        std::array<float, 4> clearColor = {0, 0, 0, 1};
        std::vector<TextureStageList> textureLists;
        FrameBudget budget;
    };

    // Each stage list has at least one stage; stage names are non-empty and unique in their list, and texture stage
    // list names are non-empty and unique. A texture stage list's target has a colour format and a sampleCount of 1, 2,
    // 4 or 8. The budget has at least 1 render list. A breach is InvalidArgument naming the stage, the list or the
    // budget's member, or saying which list has no stage.
    [[nodiscard]] std::expected<void, ngen::Error> validate(const RendererConfiguration &configuration);
} // namespace ngen::renderer
