// Spec: render-graph. Behaviour changes go through it.
#include <ngen/renderer/render_graph.h>

#include <algorithm>
#include <cmath>
#include <numeric>
#include <optional>
#include <string>
#include <unordered_set>
#include <utility>
#include <variant>

namespace ngen::renderer
{
    namespace
    {
        // What the graph tracks about a resource while compiling.
        struct ResourceTrack
        {
            rhi::BarrierTarget target;
            rhi::ResourceState state;
            bool written = false;
            // The index (in compiled passes) of the last pass that used it as depth; none when no earlier pass did.
            std::optional<size_t> lastDepthPass;
        };

        // Whether a pass's shaders may read the target. A different name from the variant entry point, so a
        // target added to the variant has no viable overload and is a compile error here.
        bool alternativeShaderReadable(const rhi::SwapChainImage &)
        {
            return false;
        }

        bool alternativeShaderReadable(const rhi::SwapChainDepth &)
        {
            return false;
        }

        bool alternativeShaderReadable(const rhi::TestImage &)
        {
            return true;
        }

        bool shaderReadable(const rhi::BarrierTarget &target)
        {
            return std::visit([](const auto &alternative) { return alternativeShaderReadable(alternative); }, target);
        }

        // What an error message calls the target.
        const char *alternativeName(const rhi::SwapChainImage &)
        {
            return "the swap chain image";
        }

        const char *alternativeName(const rhi::SwapChainDepth &)
        {
            return "the swap chain's depth image";
        }

        const char *alternativeName(const rhi::TestImage &)
        {
            return "a test image";
        }

        const char *targetName(const rhi::BarrierTarget &target)
        {
            return std::visit([](const auto &alternative) { return alternativeName(alternative); }, target);
        }

        // How a duplicate-import error spells the target: the type's name, with a test image's id.
        std::string alternativeSpelling(const rhi::SwapChainImage &)
        {
            return "SwapChainImage";
        }

        std::string alternativeSpelling(const rhi::SwapChainDepth &)
        {
            return "SwapChainDepth";
        }

        std::string alternativeSpelling(const rhi::TestImage &image)
        {
            return "TestImage{" + std::to_string(image.id) + "}";
        }

        std::string targetSpelling(const rhi::BarrierTarget &target)
        {
            return std::visit([](const auto &alternative) { return alternativeSpelling(alternative); }, target);
        }

        // Whether a device has an image behind the target, so a pass may record against it.
        bool alternativeHasDeviceImage(const rhi::SwapChainImage &)
        {
            return true;
        }

        bool alternativeHasDeviceImage(const rhi::SwapChainDepth &)
        {
            return true;
        }

        bool alternativeHasDeviceImage(const rhi::TestImage &)
        {
            return false;
        }

        bool hasDeviceImage(const rhi::BarrierTarget &target)
        {
            return std::visit([](const auto &alternative) { return alternativeHasDeviceImage(alternative); }, target);
        }

        // Whether a pass may render to the target as its colour target.
        bool alternativeColorRenderable(const rhi::SwapChainImage &)
        {
            return true;
        }

        bool alternativeColorRenderable(const rhi::SwapChainDepth &)
        {
            return false;
        }

        bool alternativeColorRenderable(const rhi::TestImage &)
        {
            return true;
        }

        bool colorRenderable(const rhi::BarrierTarget &target)
        {
            return std::visit([](const auto &alternative) { return alternativeColorRenderable(alternative); }, target);
        }

        // Whether a pass may render to the target as its depth target.
        bool alternativeDepthRenderable(const rhi::SwapChainImage &)
        {
            return false;
        }

        bool alternativeDepthRenderable(const rhi::SwapChainDepth &)
        {
            return true;
        }

        bool alternativeDepthRenderable(const rhi::TestImage &)
        {
            return true;
        }

        bool depthRenderable(const rhi::BarrierTarget &target)
        {
            return std::visit([](const auto &alternative) { return alternativeDepthRenderable(alternative); }, target);
        }

        bool hasDefinedContents(const ResourceTrack &track)
        {
            return track.written || track.state != rhi::ResourceState::Undefined;
        }

        std::unexpected<ngen::Error> invalid(const std::string &pass, const std::string &reason)
        {
            return std::unexpected(
                ngen::makeError(ngen::ErrorCode::InvalidArgument, "pass \"" + pass + "\": " + reason));
        }

        // Marks the last pass that used the resource as depth as storing it, because a later pass uses its contents.
        void keepDepthContents(CompiledGraph &graph, const ResourceTrack &track)
        {
            if (track.lastDepthPass)
            {
                graph.passes[*track.lastDepthPass].depthTarget->store = rhi::StoreOp::Store;
            }
        }

        // Checks that a pass is legal against the graph's state before it runs. A valid pass's name is added to
        // names; index is its position in addPass order, used to name a pass with no name.
        [[nodiscard]] std::expected<void, ngen::Error> validatePass(const PassDescription &pass, const size_t index,
                                                      std::unordered_set<std::string> &names,
                                                      const std::vector<ResourceTrack> &tracks)
        {
            const auto issued = [&tracks](const ResourceId id) { return id.index < tracks.size(); };

            if (pass.name.empty())
            {
                return invalid("#" + std::to_string(index), "name is empty");
            }
            if (!names.insert(pass.name).second)
            {
                return invalid(pass.name, "name is used by more than one pass");
            }
            if (!issued(pass.color.target))
            {
                return invalid(pass.name, "color.target is not a resource of this graph");
            }
            if (!colorRenderable(tracks[pass.color.target.index].target))
            {
                return invalid(pass.name,
                               "color.target is the swap chain depth image, which cannot be rendered to as colour");
            }
            if (pass.depth)
            {
                const DepthWrite &depth = *pass.depth;
                if (!issued(depth.target))
                {
                    return invalid(pass.name, "depth.target is not a resource of this graph");
                }
                if (!depthRenderable(tracks[depth.target.index].target))
                {
                    return invalid(pass.name,
                                   "depth.target is the swap chain image, which cannot be rendered to as depth");
                }
                if (depth.target == pass.color.target)
                {
                    return invalid(pass.name, "depth.target is the pass's own colour target");
                }
                if (!std::isfinite(depth.clearDepth) || depth.clearDepth < 0 || depth.clearDepth > 1)
                {
                    return invalid(pass.name, "depth.clearDepth is not a finite value from 0 to 1");
                }
            }
            for (const ResourceId read : pass.reads)
            {
                if (!issued(read))
                {
                    return invalid(pass.name, "reads names a resource not in this graph");
                }
                if (read == pass.color.target)
                {
                    return invalid(pass.name, "reads its own colour target");
                }
                if (pass.depth && read == pass.depth->target)
                {
                    return invalid(pass.name, "reads its own depth target");
                }
                if (!hasDefinedContents(tracks[read.index]))
                {
                    return invalid(pass.name, "reads a resource with no defined contents");
                }
                if (!shaderReadable(tracks[read.index].target))
                {
                    return invalid(pass.name, std::string("reads ") + targetName(tracks[read.index].target) +
                                                  ", which shaders cannot read");
                }
            }
            return {};
        }
    } // namespace

    ResourceId RenderGraph::importTarget(const rhi::BarrierTarget target, const rhi::ResourceState current)
    {
        resources_.push_back({target, current});
        return ResourceId{static_cast<uint32_t>(resources_.size() - 1)};
    }

    void RenderGraph::addPass(PassDescription pass)
    {
        passes_.push_back(std::move(pass));
    }

    void RenderGraph::clear()
    {
        resources_.clear();
        passes_.clear();
    }

    std::vector<size_t> RenderGraph::runOrder() const
    {
        std::vector<size_t> indices(passes_.size());
        std::iota(indices.begin(), indices.end(), size_t{0});
        std::ranges::stable_sort(
            indices, [this](const size_t a, const size_t b) { return passes_[a].order < passes_[b].order; });
        return indices;
    }

    std::expected<CompiledGraph, ngen::Error> RenderGraph::compile() const
    {
        // One image has one state track, so an image imported twice is refused before any pass is looked at.
        std::vector<ResourceTrack> tracks;
        tracks.reserve(resources_.size());
        for (const Resource &resource : resources_)
        {
            const auto imported = [&resource](const ResourceTrack &track) { return track.target == resource.target; };
            if (std::ranges::any_of(tracks, imported))
            {
                return std::unexpected(ngen::makeError(
                    ngen::ErrorCode::InvalidArgument,
                    "compile: " + targetSpelling(resource.target) + " is imported twice"));
            }
            tracks.push_back({resource.target, resource.state});
        }

        CompiledGraph graph;
        std::unordered_set<std::string> names;

        for (const size_t index : runOrder())
        {
            const PassDescription &pass = passes_[index];
            if (auto valid = validatePass(pass, index, names, tracks); !valid)
            {
                return std::unexpected(std::move(valid.error()));
            }

            CompiledPass compiled;
            compiled.name = pass.name;

            ResourceTrack &color = tracks[pass.color.target.index];
            if (color.state != rhi::ResourceState::ColorAttachment || color.written)
            {
                compiled.barriers.push_back(
                    {color.target, color.state, rhi::ResourceState::ColorAttachment});
            }

            if (pass.color.clear)
            {
                compiled.colorTarget = {rhi::LoadOp::Clear, rhi::StoreOp::Store, *pass.color.clear};
            }
            else
            {
                compiled.colorTarget.load = hasDefinedContents(color) ? rhi::LoadOp::Load : rhi::LoadOp::DontCare;
                compiled.colorTarget.store = rhi::StoreOp::Store;
            }
            if (compiled.colorTarget.load == rhi::LoadOp::Load)
            {
                keepDepthContents(graph, color);
            }
            color.state = rhi::ResourceState::ColorAttachment;
            color.written = true;

            if (pass.depth)
            {
                ResourceTrack &depth = tracks[pass.depth->target.index];
                if (depth.state != rhi::ResourceState::DepthAttachment || depth.written)
                {
                    compiled.barriers.push_back({depth.target, depth.state, rhi::ResourceState::DepthAttachment});
                }

                // The first use in the frame clears, whatever state the image was imported in; contents are stored
                // only when a later pass uses them.
                const bool usedBefore = depth.lastDepthPass.has_value();
                compiled.depthTarget = rhi::DepthTarget{usedBefore ? rhi::LoadOp::Load : rhi::LoadOp::Clear,
                                                        rhi::StoreOp::DontCare, pass.depth->clearDepth};
                if (usedBefore)
                {
                    keepDepthContents(graph, depth);
                }
                depth.lastDepthPass = graph.passes.size();
                depth.state = rhi::ResourceState::DepthAttachment;
                depth.written = true;
            }

            for (const ResourceId read : pass.reads)
            {
                ResourceTrack &track = tracks[read.index];
                keepDepthContents(graph, track);
                if (track.state != rhi::ResourceState::ShaderRead)
                {
                    compiled.barriers.push_back(
                        {track.target, track.state, rhi::ResourceState::ShaderRead});
                }
                track.state = rhi::ResourceState::ShaderRead;
                track.written = false;
            }

            graph.passes.push_back(std::move(compiled));
        }
        return graph;
    }

    std::expected<void, ngen::Error> RenderGraph::execute(rhi::CommandList &commands) const
    {
        const auto compiled = compile();
        if (!compiled)
        {
            return std::unexpected(compiled.error());
        }

        // Nothing is recorded unless every pass can be: no device has an image behind a TestImage.
        const std::vector<size_t> order = runOrder();
        const auto onDeviceImage = [this](const ResourceId id) { return hasDeviceImage(resources_[id.index].target); };
        for (const size_t index : order)
        {
            const PassDescription &pass = passes_[index];
            if (!onDeviceImage(pass.color.target) || (pass.depth && !onDeviceImage(pass.depth->target)) ||
                !std::ranges::all_of(pass.reads, onDeviceImage))
            {
                return invalid(pass.name,
                               "writes, reads or uses as depth a TestImage, which no device has an image behind");
            }
        }

        for (size_t i = 0; i < order.size(); ++i)
        {
            const CompiledPass &pass = compiled->passes[i];
            for (const rhi::Barrier &barrier : pass.barriers)
            {
                commands.barrier(barrier);
            }
            commands.beginRendering(pass.colorTarget, pass.depthTarget ? &*pass.depthTarget : nullptr);
            if (const auto &record = passes_[order[i]].record)
            {
                record(commands);
            }
            commands.endRendering();
        }
        return {};
    }
} // namespace ngen::renderer
