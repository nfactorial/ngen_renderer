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
#include <span>
#include <string>
#include <string_view>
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

    // The most one frame's graph holds: its passes, its imported resources and, over all its passes together, their
    // reads and the characters of their names.
    struct GraphLimits
    {
        size_t passes = 128;
        size_t imports = 128;
        size_t reads = 256;
        size_t nameBytes = 4096;

        friend bool operator==(const GraphLimits &, const GraphLimits &) = default;
    };

    // Owns one frame's passes and resources, and turns their declarations into an ordered frame with every
    // barrier and load op decided. Filled, compiled or executed, then cleared for the next frame.
    //
    // Its storage is a fixed size, given when it is made: it is never exceeded and never grows. A frame that needs more
    // fails to compile. Filling, clearing and executing a graph allocate nothing, whatever each frame holds, unless a
    // call returns an error, provided each record callback is one its std::function holds without allocating. What the
    // CommandList allocates to record the commands is not the graph's.
    class RenderGraph
    {
    public:
        // Allocates the storage for that much.
        explicit RenderGraph(const GraphLimits &limits = {});
        ~RenderGraph() = default;
        // The graph moved from is left empty, with limits of 0.
        RenderGraph(RenderGraph &&other) noexcept;
        RenderGraph &operator=(RenderGraph &&other) noexcept;
        RenderGraph(const RenderGraph &) = delete;
        RenderGraph &operator=(const RenderGraph &) = delete;

        // An import past the limit is left out, and gets an id no graph issues.
        ResourceId importTarget(rhi::BarrierTarget target, rhi::ResourceState current);
        // Copies the pass into the graph's storage, so a caller can fill one description again for the next pass. A
        // pass that takes any of the limits past its amount is left out whole.
        void addPass(const PassDescription &pass);

        // Pure: compiling twice gives equal results. InvalidArgument when the graph was given more than a limit since
        // it was made or last cleared, what was left out included; then when an import is a null texture, used by a
        // pass or not, or repeats an earlier one; then when a pass is not valid.
        [[nodiscard]] std::expected<CompiledGraph, ngen::Error> compile() const;

        // Compiles, then records each pass's barriers, beginRendering, its callback and endRendering. When
        // compiling fails nothing is recorded. A pass that writes, reads or uses as depth a TestImage import is
        // InvalidArgument naming the first such pass in run order, and nothing is recorded.
        [[nodiscard]] std::expected<void, ngen::Error> execute(rhi::CommandList &commands);

        // Removes every pass and resource. The record callbacks are released.
        void clear();

    private:
        // What the graph was given since it was made or last cleared, what was left out included.
        struct Given
        {
            size_t passes = 0;
            size_t imports = 0;
            size_t reads = 0;
            size_t nameBytes = 0;
        };

        // Consecutive elements of a block that every pass takes a part of.
        struct Part
        {
            size_t first = 0;
            size_t count = 0;
        };

        struct Resource
        {
            rhi::BarrierTarget target;
            rhi::ResourceState state;
        };

        // A PassDescription whose name and reads are in the graph's blocks.
        struct Pass
        {
            Part name; // of names_
            int32_t order;
            ColorWrite color;
            std::optional<DepthWrite> depth;
            Part reads; // of reads_
            std::function<void(rhi::CommandList &)> record;
        };

        // What compiling tracks about a resource.
        struct ResourceTrack
        {
            rhi::BarrierTarget target;
            rhi::ResourceState state;
            bool written = false;
            bool usedAsDepth = false;
            // The position in run order of a pass that used it as depth, until a later pass uses it and so decides
            // whether that pass stores its depth.
            std::optional<size_t> openDepthPass;

            [[nodiscard]] bool hasDefinedContents() const
            {
                return written || state != rhi::ResourceState::Undefined;
            }
        };

        // What is recorded for a pass besides its callback.
        struct PassCommands
        {
            Part barriers; // of the Compilation's barriers
            rhi::ColorTarget colorTarget;
            std::optional<rhi::DepthTarget> depthTarget;
        };

        // What compiling works in and makes.
        struct Compilation
        {
            std::vector<ResourceTrack> tracks;
            std::vector<size_t> order; // indices into passes_ in run order: ascending `order`, then the order added
            std::vector<PassCommands> commands; // one for each pass, in run order
            std::vector<rhi::Barrier> barriers; // every pass's, a part for each

            [[nodiscard]] std::span<const rhi::Barrier> barriersOf(const PassCommands &pass) const
            {
                return std::span(barriers).subspan(pass.barriers.first, pass.barriers.count);
            }
        };

        // A Compilation with room for any graph of that many passes and imports.
        [[nodiscard]] static Compilation compilationFor(size_t passes, size_t imports);

        [[nodiscard]] std::string_view nameOf(const Pass &pass) const;
        [[nodiscard]] std::span<const ResourceId> readsOf(const Pass &pass) const;

        // The parts of compiling, in the order they run. Only an error allocates, when the compilation has room for the
        // graph.
        [[nodiscard]] std::expected<void, ngen::Error> compileInto(Compilation &compilation) const;
        [[nodiscard]] std::expected<void, ngen::Error> checkLimits() const;
        // Fills the compilation's tracks.
        [[nodiscard]] std::expected<void, ngen::Error> trackImports(Compilation &compilation) const;
        // Checks that the pass at that position in run order is legal against the resources' state before it runs.
        [[nodiscard]] std::expected<void, ngen::Error> validatePass(const Compilation &compilation,
                                                                    size_t position) const;

        GraphLimits limits_;
        Given given_;
        // Each has its limit's room from when the graph is made, and only what fits in it is added.
        std::vector<Resource> resources_;
        std::vector<Pass> passes_;
        std::vector<ResourceId> reads_; // every pass's, a part for each
        std::string names_;             // every pass's, a part for each
        Compilation executed_;          // execute()'s
    };
} // namespace ngen::renderer
