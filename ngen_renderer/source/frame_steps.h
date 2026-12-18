// Spec: renderer. Behaviour changes go through it.
#pragma once

#include "sprite_path.h"

#include <ngen/error.h>
#include <ngen/renderer/configuration.h>
#include <ngen/renderer/material.h>
#include <ngen/renderer/render_graph.h>
#include <ngen/renderer/render_list.h>
#include <ngen/rhi/handle.h>

#include <array>
#include <cstddef>
#include <expected>
#include <span>
#include <vector>

// The steps `Renderer::render` runs, apart from the device calls, so a test can run each on its own. Internal: no
// public header declares them.
namespace ngen::renderer
{
    // What one stage's pass draws besides its sprites: its draw items and mesh items in list order, and the camera
    // group its mesh items bind (null when it has none).
    struct StageDraws
    {
        std::vector<const DrawItem *> items;
        std::vector<const MeshItem *> meshes;
        rhi::BindGroupHandle cameraGroup;
    };

    // Checks every draw item, camera, mesh item and sprite, in that order, against the configured stages, and each
    // mesh item's material and light set against the store and the list's pool. Calls nothing on a device.
    [[nodiscard]] std::expected<void, ngen::Error> checkList(const RenderList &list,
                                                             const RendererConfiguration &configuration,
                                                             const MaterialStore &materials);

    // One entry per stage, holding that stage's draw items and mesh items in list order, with a null camera group.
    // The list must have passed `checkList`, so every stage index is below `stageCount`. The entries point into the
    // list.
    [[nodiscard]] std::vector<StageDraws> stageDraws(const RenderList &list, size_t stageCount);

    // The camera the stage has in the list, or null when it has none.
    [[nodiscard]] const Camera *cameraOf(const RenderList &list, StageId stage);

    // The camera group's uniform block: `view`, then `projection`, each as its 16 floats in `Matrix4` order, then the
    // camera's world position as 4 floats. Calls nothing on a device.
    [[nodiscard]] std::array<float, 36> cameraBlock(const Camera &camera);

    // The frame's graph: the swap chain import, one pass for each stage with draw items, mesh items or sprites (the
    // first clearing, with depth for a stage with `depth`), or the lone "Clear" pass. Each pass records its stage's
    // draws. Calls nothing on a device. `stages`, `sprites` and `materials` must outlive the graph's execution.
    [[nodiscard]] RenderGraph buildFrameGraph(const RendererConfiguration &configuration,
                                              std::span<const StageDraws> stages, const SpriteFrame &sprites,
                                              rhi::BindGroupHandle frameGroup, const MaterialStore &materials,
                                              size_t lightCount);
} // namespace ngen::renderer
