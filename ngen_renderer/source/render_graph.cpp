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
            bool usedAsDepth = false;
            // The index (in compiled passes) of a pass that used it as depth, until a later pass uses it and so decides
            // whether that pass stores its depth.
            std::optional<size_t> openDepthPass;
        };

        // The texture each kind of target names, null for one that is no texture. One overload per BarrierTarget
        // alternative, named apart from the visit that calls them so a target added later fails to compile here.
        rhi::TextureHandle alternativeTexture(const rhi::SwapChainImage &)
        {
            return {};
        }

        rhi::TextureHandle alternativeTexture(const rhi::SwapChainDepth &)
        {
            return {};
        }

        rhi::TextureHandle alternativeTexture(const rhi::TextureHandle &texture)
        {
            return texture;
        }

        rhi::TextureHandle alternativeTexture(const rhi::TestImage &)
        {
            return {};
        }

        rhi::TextureHandle namedTexture(const rhi::BarrierTarget &target)
        {
            return std::visit([](const auto &alternative) { return alternativeTexture(alternative); }, target);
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

        // Called for every use of a resource. The first use after a depth pass decides that pass's depth store: Store
        // when this use needs the contents. Uses after it don't change the decision.
        void settleDepthStore(CompiledGraph &graph, ResourceTrack &track, const bool needsContents)
        {
            if (needsContents && track.openDepthPass)
            {
                graph.passes[*track.openDepthPass].depthTarget->store = rhi::StoreOp::Store;
            }
            track.openDepthPass.reset();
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
            const rhi::BarrierTargetTraits color = rhi::barrierTargetTraits(tracks[pass.color.target.index].target);
            if (!color.colorRenderable)
            {
                return invalid(pass.name, std::string("color.target is ") + color.name +
                                              ", which cannot be rendered to as colour");
            }
            if (pass.depth)
            {
                const DepthWrite &depth = *pass.depth;
                if (!issued(depth.target))
                {
                    return invalid(pass.name, "depth.target is not a resource of this graph");
                }
                const rhi::BarrierTargetTraits traits = rhi::barrierTargetTraits(tracks[depth.target.index].target);
                if (!traits.depthRenderable)
                {
                    return invalid(pass.name, std::string("depth.target is ") + traits.name +
                                                  ", which cannot be rendered to as depth");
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
                const rhi::BarrierTargetTraits traits = rhi::barrierTargetTraits(tracks[read.index].target);
                if (!traits.shaderReadable)
                {
                    return invalid(pass.name,
                                   std::string("reads ") + traits.name + ", which shaders cannot read");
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
        // Imports are checked before any pass is looked at. A null texture is refused, because a null texture in a
        // compiled target means the swap chain's image, and so is a second import, because one image has one state
        // track.
        std::vector<ResourceTrack> tracks;
        tracks.reserve(resources_.size());
        for (const Resource &resource : resources_)
        {
            const auto *const texture = std::get_if<rhi::TextureHandle>(&resource.target);
            if (texture && texture->isNull())
            {
                return std::unexpected(ngen::makeError(ngen::ErrorCode::InvalidArgument,
                                                       "compile: a null texture is imported"));
            }
            const auto imported = [&resource](const ResourceTrack &track) { return track.target == resource.target; };
            if (std::ranges::any_of(tracks, imported))
            {
                return std::unexpected(ngen::makeError(
                    ngen::ErrorCode::InvalidArgument,
                    "compile: " + rhi::barrierTargetTraits(resource.target).spelling + " is imported twice"));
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
            compiled.colorTarget.texture = namedTexture(color.target);
            settleDepthStore(graph, color, compiled.colorTarget.load == rhi::LoadOp::Load);
            color.state = rhi::ResourceState::ColorAttachment;
            color.written = true;

            if (pass.depth)
            {
                ResourceTrack &depth = tracks[pass.depth->target.index];
                if (depth.state != rhi::ResourceState::DepthAttachment || depth.written)
                {
                    compiled.barriers.push_back({depth.target, depth.state, rhi::ResourceState::DepthAttachment});
                }

                // The first use in the frame clears, whatever state the image was imported in, and so does a pass that
                // asks to; contents are stored only when the next pass to use the image needs them.
                const rhi::LoadOp load =
                    pass.depth->clear || !depth.usedAsDepth ? rhi::LoadOp::Clear : rhi::LoadOp::Load;
                compiled.depthTarget = rhi::DepthTarget{load, rhi::StoreOp::DontCare, pass.depth->clearDepth,
                                                        namedTexture(depth.target)};
                settleDepthStore(graph, depth, load == rhi::LoadOp::Load);
                depth.usedAsDepth = true;
                depth.openDepthPass = graph.passes.size();
                depth.state = rhi::ResourceState::DepthAttachment;
                depth.written = true;
            }

            for (const ResourceId read : pass.reads)
            {
                ResourceTrack &track = tracks[read.index];
                settleDepthStore(graph, track, true);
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
        const auto onDeviceImage = [this](const ResourceId id) {
            return rhi::barrierTargetTraits(resources_[id.index].target).deviceImage;
        };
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
