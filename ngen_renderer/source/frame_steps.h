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
#include <cstdint>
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

    // The number of stages of the configuration's longest stage list.
    [[nodiscard]] size_t mostStages(const RendererConfiguration &configuration);

    // What messages and passes call the frame's action of that index: "action <index>".
    [[nodiscard]] std::string actionName(size_t index);

    // What one stage's pass draws besides its sprites: the places in its render list of its draw items and of its mesh
    // items, each in list order, and the camera group its mesh items bind (null when it has none).
    struct StageDraws
    {
        std::span<const uint32_t> items;
        std::span<const uint32_t> meshes;
        rhi::BindGroupHandle cameraGroup;
    };

    // What one stage list draws in the frame. The textures are null for the main one, which draws to the swap chain;
    // for an action `color` is not, and `depth` is not when its stage list has a stage with depth.
    struct ListDraws
    {
        StageListId stageList;
        rhi::TextureHandle color;
        rhi::TextureHandle depth;
        const RenderList *list = nullptr;     // what the places in `stages` are of; set for every list
        std::span<const StageDraws> stages;   // one per stage of the stage list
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

    // Fills `stages`, one entry per stage, with the places in the list of that stage's draw items and of its mesh
    // items, each in list order, and a null camera group. The places are written to the front of `places`, which has
    // room for one for each draw item and mesh item of the list, and the entries point there. Returns how many it
    // wrote. The list must have passed `checkList`, so every stage index is below the number of `stages`.
    [[nodiscard]] size_t stageDraws(const RenderList &list, std::span<uint32_t> places, std::span<StageDraws> stages);

    // The camera the stage has in the list, or null when it has none.
    [[nodiscard]] const Camera *cameraOf(const RenderList &list, StageId stage);

    // The camera group's uniform block: `view`, then `projection`, each as its 16 floats in `Matrix4` order, then the
    // camera's world position as 4 floats. Calls nothing on a device.
    [[nodiscard]] std::array<float, 36> cameraBlock(const Camera &camera);

    // What the graph of any frame within the configuration's budget needs: the most is a frame of budget.renderLists
    // lists, each on images of its own and drawing in every stage of the longest stage list.
    [[nodiscard]] GraphLimits graphLimits(const RendererConfiguration &configuration);

    // The render graph every frame is built in, of the configuration's graphLimits, and what building it needs. All of
    // it is allocated when it is made and never grows. Neither copied nor moved: the graph's passes refer to it.
    class FrameGraph
    {
    public:
        explicit FrameGraph(const RendererConfiguration &configuration);
        FrameGraph(const FrameGraph &) = delete;
        FrameGraph &operator=(const FrameGraph &) = delete;

    private:
        friend RenderGraph &buildFrameGraph(const RendererConfiguration &configuration,
                                            std::span<const ListDraws> lists, const MaterialStore &materials,
                                            const FrameConstants &constants, FrameGraph &frame);

        // What a pass of a stage draws. The pass's callback holds a pointer to it, because the standard libraries
        // differ in how much a std::function holds without allocating, and a pointer fits all of them.
        struct PassDraws
        {
            const ListDraws *list;
            size_t stage;
            bool depth; // the pass has depth
            const MaterialStore *materials;
            const FrameConstants *constants;
        };

        struct Import
        {
            rhi::BarrierTarget target;
            ResourceId id;
        };

        // The images the list draws to. Each is imported when it is first asked for, and once, however many lists draw
        // to it: the graph refuses a second import.
        ResourceId importColor(const ListDraws &list);
        ResourceId importDepth(const ListDraws &list);
        ResourceId importOnce(const rhi::BarrierTarget &target, rhi::ResourceState state);

        RenderGraph graph_;
        // Each has room for the most any frame within the budget needs, so what the graph's passes refer to stays put.
        std::vector<PassDraws> passDraws_; // one for each pass of a stage
        std::vector<Import> imports_;
        std::vector<ResourceId> drawn_; // what the frame's earlier actions drew to, each once
        PassDescription pass_;          // written again for each pass
    };

    // Clears the frame graph's RenderGraph, fills it from the lists in the order drawn, the actions', then the main
    // one, and returns it. Each list has one pass for each stage with draw items, mesh items or sprites (the first
    // clearing, with depth for a stage with `depth`), or one pass that only clears, and every pass reads what the
    // earlier actions drew to. Each pass records its stage's draws, its draw items' push constants being read from
    // `constants`, which holds them all. Calls nothing on a device. The configuration is the one `frame` was made from,
    // and the lists are within its budget. What it is given, and what that points to, must outlive the graph's
    // execution.
    [[nodiscard]] RenderGraph &buildFrameGraph(const RendererConfiguration &configuration,
                                               std::span<const ListDraws> lists, const MaterialStore &materials,
                                               const FrameConstants &constants, FrameGraph &frame);
} // namespace ngen::renderer
