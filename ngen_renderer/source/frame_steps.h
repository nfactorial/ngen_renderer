// Spec: renderer. Behaviour changes go through it.
#pragma once

#include "sprite_path.h"

#include <ngen/error.h>
#include <ngen/renderer/configuration.h>
#include <ngen/renderer/frame_constants.h>
#include <ngen/renderer/material.h>
#include <ngen/renderer/render_graph.h>
#include <ngen/renderer/render_list.h>
#include <ngen/rhi/device.h>
#include <ngen/rhi/handle.h>

#include <array>
#include <cstddef>
#include <expected>
#include <span>
#include <string>
#include <vector>

// The steps `Renderer::render` runs, apart from the device calls, so a test can run each on its own. Internal: no
// public header declares them.
namespace ngen::renderer
{
    // The stages of a stage list the configuration has.
    [[nodiscard]] const std::vector<StageDescription> &stagesOf(const RendererConfiguration &configuration,
                                                                StageListId stageList);

    // Whether the stage list is an action's, which draws to textures, rather than the main one.
    [[nodiscard]] bool isAction(StageListId stageList);

    // What messages and passes call the frame's action of that index: "action <index>".
    [[nodiscard]] std::string actionName(size_t index);

    // What one stage's pass draws besides its sprites: its draw items and mesh items in list order, and the camera
    // group its mesh items bind (null when it has none).
    struct StageDraws
    {
        std::vector<const DrawItem *> items;
        std::vector<const MeshItem *> meshes;
        rhi::BindGroupHandle cameraGroup;
    };

    // What one stage list draws in the frame. The textures are null for the main one, which draws to the swap chain;
    // for an action `color` is not, and `depth` is not when its stage list has a stage with depth.
    struct ListDraws
    {
        StageListId stageList;
        rhi::TextureHandle color;
        rhi::TextureHandle depth;
        std::vector<StageDraws> stages;       // one per stage of the stage list
        const SpriteFrame *sprites = nullptr; // set for every list, to an empty one when it has no sprites
        rhi::BindGroupHandle frameGroup;
        size_t lightCount = 0;
    };

    // Checks each action, in order: its stage list, its textures, then its render list as checkList does. The lights
    // of the list are not checked: packing them does. Asks the device only for textureDescription. A breach is
    // InvalidArgument starting "render: action <i>: ".
    [[nodiscard]] std::expected<void, ngen::Error> checkActions(std::span<const RenderToTextureAction> actions,
                                                                const RendererConfiguration &configuration,
                                                                const MaterialStore &materials,
                                                                const FrameConstants &constants,
                                                                const rhi::Device &device);

    // Checks every draw item, camera, mesh item and sprite, in that order, against the stages of that stage list, which
    // is configured, each draw item's push constants against `constants`, and each mesh item's material and light set
    // against the store and the list's pool. Calls nothing on a device.
    [[nodiscard]] std::expected<void, ngen::Error> checkList(const RenderList &list,
                                                             const RendererConfiguration &configuration,
                                                             const MaterialStore &materials,
                                                             const FrameConstants &constants,
                                                             StageListId stageList = {});

    // One entry per stage, holding that stage's draw items and mesh items in list order, with a null camera group.
    // The list must have passed `checkList`, so every stage index is below `stageCount`. The entries point into the
    // list.
    [[nodiscard]] std::vector<StageDraws> stageDraws(const RenderList &list, size_t stageCount);

    // The camera the stage has in the list, or null when it has none.
    [[nodiscard]] const Camera *cameraOf(const RenderList &list, StageId stage);

    // The camera group's uniform block: `view`, then `projection`, each as its 16 floats in `Matrix4` order, then the
    // camera's world position as 4 floats. Calls nothing on a device.
    [[nodiscard]] std::array<float, 36> cameraBlock(const Camera &camera);

    // What the graph of any frame within the configuration's budget needs: the most is a frame of budget.renderLists
    // lists, each on images of its own and drawing in every stage of the longest stage list.
    [[nodiscard]] GraphLimits graphLimits(const RendererConfiguration &configuration);

    // The frame's graph, of the configuration's graphLimits, from the lists in the order drawn: the actions', then the
    // main one. Each list has one pass for each stage with draw items, mesh items or sprites (the first clearing, with
    // depth for a stage with `depth`), or one pass that only clears, and every pass reads what the earlier actions drew
    // to. Each pass records its stage's draws, its draw items' push constants being read from `constants`, which holds
    // them all. Calls nothing on a device. What it is given, and what that points to, must outlive the graph's
    // execution.
    [[nodiscard]] RenderGraph buildFrameGraph(const RendererConfiguration &configuration,
                                              std::span<const ListDraws> lists, const MaterialStore &materials,
                                              const FrameConstants &constants);
} // namespace ngen::renderer
