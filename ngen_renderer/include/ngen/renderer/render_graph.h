// Spec: render-graph. Behaviour changes go through it.
#pragma once

#include <ngen/error.h>
#include <ngen/rhi/command_list.h>
#include <ngen/rhi/descriptions.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <functional>
#include <optional>
#include <string>
#include <vector>

namespace ngen::renderer
{
    struct ResourceId
    {
        uint32_t index;

        friend bool operator==(const ResourceId &, const ResourceId &) = default;
    };

    // The pass's colour target, cleared to `clear` when it is given. `target` starts as an id no graph issues,
    // so a pass that never set it fails to compile.
    struct ColorWrite
    {
        ResourceId target{UINT32_MAX};
        std::optional<std::array<float, 4>> clear;
    };

    // The pass's depth attachment, cleared to `clearDepth` when `clear` is set or the pass is the first in the frame to
    // use `target` as depth. `target` starts as an id no graph issues, so a pass that never set it fails to compile.
    struct DepthWrite
    {
        ResourceId target{UINT32_MAX};
        float clearDepth = 0;
        bool clear = false;
    };

    struct PassDescription
    {
        std::string name;
        int32_t order = 0;
        ColorWrite color;
        std::optional<DepthWrite> depth;
        std::vector<ResourceId> reads;
        std::function<void(rhi::CommandList &)> record;
    };

    // The barriers recorded before the pass, its colour target, and its depth target, set exactly when the pass
    // has depth.
    struct CompiledPass
    {
        std::string name;
        std::vector<rhi::Barrier> barriers;
        rhi::ColorTarget colorTarget;
        std::optional<rhi::DepthTarget> depthTarget;
    };

    struct CompiledGraph
    {
        std::vector<CompiledPass> passes;
    };

    // Owns one frame's passes and resources, and turns their declarations into an ordered frame with every
    // barrier and load op decided. Filled, compiled or executed, then cleared for the next frame.
    class RenderGraph
    {
    public:
        ResourceId importTarget(rhi::BarrierTarget target, rhi::ResourceState current);
        // Copies the pass into storage the graph keeps, so a caller can fill one description again for the next pass.
        void addPass(const PassDescription &pass);

        // Pure: compiling twice gives equal results. An import that is a null texture, used by a pass or not, or that
        // repeats an earlier one is InvalidArgument.
        [[nodiscard]] std::expected<CompiledGraph, ngen::Error> compile() const;

        // Compiles, then records each pass's barriers, beginRendering, its callback and endRendering. When
        // compiling fails nothing is recorded. A pass that writes, reads or uses as depth a TestImage import is
        // InvalidArgument naming the first such pass in run order, and nothing is recorded.
        [[nodiscard]] std::expected<void, ngen::Error> execute(rhi::CommandList &commands);

        // Removes every pass and resource, keeping their storage for the next frame. The record callbacks are
        // released.
        void clear();

    private:
        struct Resource
        {
            rhi::BarrierTarget target;
            rhi::ResourceState state;
        };

        // What compiling tracks about a resource.
        struct ResourceTrack
        {
            rhi::BarrierTarget target;
            rhi::ResourceState state;
            bool written = false;
            bool usedAsDepth = false;
            // The index (in compiled passes) of a pass that used it as depth, until a later pass uses it and so decides
            // whether that pass stores its depth.
            std::optional<size_t> openDepthPass;

            [[nodiscard]] bool hasDefinedContents() const
            {
                return written || state != rhi::ResourceState::Undefined;
            }
        };

        // What compiling works in and makes. Its storage may be from an earlier frame: graph.passes holds at least
        // passCount() passes, and any after those are left from earlier frames.
        struct Compilation
        {
            std::vector<ResourceTrack> tracks;
            std::vector<size_t> order; // indices into passes_ in run order: ascending `order`, then the order added
            CompiledGraph graph;
        };

        // How many of passes_ are in use. A moved-from graph has lost its passes but not its count, so the count is
        // never read without them.
        [[nodiscard]] size_t passCount() const;

        // The compiling behind compile() and execute().
        [[nodiscard]] std::expected<void, ngen::Error> compileInto(Compilation &compilation) const;

        std::vector<Resource> resources_;
        std::vector<PassDescription> passes_; // the passes in use, then those kept for their storage
        size_t passCount_ = 0;
        Compilation executed_; // execute()'s, kept from frame to frame
    };
} // namespace ngen::renderer
