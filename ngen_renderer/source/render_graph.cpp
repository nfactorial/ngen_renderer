// Spec: render-graph. Behaviour changes go through it.
#include <ngen/renderer/render_graph.h>

#include <algorithm>
#include <cmath>
#include <numeric>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <variant>

namespace ngen::renderer
{
    namespace
    {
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

        // The traits of a target's kind, for all but its spelling. A texture's spelling can outgrow the string's own
        // storage and so allocate on every frame; its other traits hold for every render target texture, so they are
        // asked of the null one, whose spelling is short.
        rhi::BarrierTargetTraits kindTraits(const rhi::BarrierTarget &target)
        {
            return rhi::barrierTargetTraits(std::holds_alternative<rhi::TextureHandle>(target) ? rhi::TextureHandle{}
                                                                                               : target);
        }

        std::unexpected<ngen::Error> invalid(const std::string &pass, const std::string &reason)
        {
            return std::unexpected(
                ngen::makeError(ngen::ErrorCode::InvalidArgument, "pass \"" + pass + "\": " + reason));
        }

        // Called for every use of a resource. The first use after a depth pass decides that pass's depth store: Store
        // when this use needs the contents. Uses after it don't change the decision.
        void settleDepthStore(CompiledGraph &graph, std::optional<size_t> &openDepthPass, const bool needsContents)
        {
            if (needsContents && openDepthPass)
            {
                graph.passes[*openDepthPass].depthTarget->store = rhi::StoreOp::Store;
            }
            openDepthPass.reset();
        }

        // Checks that a pass is legal against the graph's state before it runs. earlier holds the passes that run
        // before it; index is its position in addPass order, used to name a pass with no name. tracks is deduced
        // because its element type is private to RenderGraph.
        [[nodiscard]] std::expected<void, ngen::Error> validatePass(const PassDescription &pass, const size_t index,
                                                                    const std::span<const CompiledPass> earlier,
                                                                    const auto &tracks)
        {
            const auto issued = [&tracks](const ResourceId id) { return id.index < tracks.size(); };

            if (pass.name.empty())
            {
                return invalid("#" + std::to_string(index), "name is empty");
            }
            // Compared one by one: a set would allocate for each name.
            if (std::ranges::find(earlier, pass.name, &CompiledPass::name) != earlier.end())
            {
                return invalid(pass.name, "name is used by more than one pass");
            }
            if (!issued(pass.color.target))
            {
                return invalid(pass.name, "color.target is not a resource of this graph");
            }
            const rhi::BarrierTargetTraits color = kindTraits(tracks[pass.color.target.index].target);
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
                const rhi::BarrierTargetTraits traits = kindTraits(tracks[depth.target.index].target);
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
                if (!tracks[read.index].hasDefinedContents())
                {
                    return invalid(pass.name, "reads a resource with no defined contents");
                }
                const rhi::BarrierTargetTraits traits = kindTraits(tracks[read.index].target);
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

    void RenderGraph::addPass(const PassDescription &pass)
    {
        const size_t count = passCount();
        if (count == passes_.size())
        {
            passes_.push_back(pass);
        }
        else
        {
            passes_[count] = pass; // every field, into the storage a pass of an earlier frame left
        }
        passCount_ = count + 1;
    }

    void RenderGraph::clear()
    {
        // What a callback captured is let go now, as removing its pass would.
        for (size_t i = 0; i < passCount(); ++i)
        {
            passes_[i].record = nullptr;
        }
        passCount_ = 0;
        resources_.clear();
    }

    size_t RenderGraph::passCount() const
    {
        return std::min(passCount_, passes_.size());
    }

    std::expected<CompiledGraph, ngen::Error> RenderGraph::compile() const
    {
        // Storage that starts empty, so the graph it makes holds these passes and no more.
        Compilation compilation;
        if (auto compiled = compileInto(compilation); !compiled)
        {
            return std::unexpected(std::move(compiled.error()));
        }
        return std::move(compilation.graph);
    }

    std::expected<void, ngen::Error> RenderGraph::compileInto(Compilation &compilation) const
    {
        // Imports are checked before any pass is looked at. A null texture is refused, because a null texture in a
        // compiled target means the swap chain's image, and so is a second import, because one image has one state
        // track.
        std::vector<ResourceTrack> &tracks = compilation.tracks;
        tracks.clear();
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

        // Passes with equal order keep the order added. The index settles it, rather than a stable sort, which
        // allocates a buffer for longer inputs.
        std::vector<size_t> &order = compilation.order;
        order.resize(passCount());
        std::iota(order.begin(), order.end(), size_t{0});
        std::ranges::sort(order, {}, [this](const size_t i) { return std::pair(passes_[i].order, i); });

        CompiledGraph &graph = compilation.graph;
        for (size_t position = 0; position < order.size(); ++position)
        {
            const size_t index = order[position];
            const PassDescription &pass = passes_[index];
            if (auto valid = validatePass(pass, index, std::span(graph.passes).first(position), tracks); !valid)
            {
                return std::unexpected(std::move(valid.error()));
            }

            if (position == graph.passes.size())
            {
                graph.passes.emplace_back();
            }
            // May hold an earlier frame's pass: every field is set again.
            CompiledPass &compiled = graph.passes[position];
            compiled.name = pass.name;
            compiled.barriers.clear();
            compiled.colorTarget = {};
            compiled.depthTarget.reset();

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
                compiled.colorTarget.load = color.hasDefinedContents() ? rhi::LoadOp::Load : rhi::LoadOp::DontCare;
                compiled.colorTarget.store = rhi::StoreOp::Store;
            }
            compiled.colorTarget.texture = namedTexture(color.target);
            settleDepthStore(graph, color.openDepthPass, compiled.colorTarget.load == rhi::LoadOp::Load);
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
                settleDepthStore(graph, depth.openDepthPass, load == rhi::LoadOp::Load);
                depth.usedAsDepth = true;
                depth.openDepthPass = position;
                depth.state = rhi::ResourceState::DepthAttachment;
                depth.written = true;
            }

            for (const ResourceId read : pass.reads)
            {
                ResourceTrack &track = tracks[read.index];
                settleDepthStore(graph, track.openDepthPass, true);
                if (track.state != rhi::ResourceState::ShaderRead)
                {
                    compiled.barriers.push_back(
                        {track.target, track.state, rhi::ResourceState::ShaderRead});
                }
                track.state = rhi::ResourceState::ShaderRead;
                track.written = false;
            }
        }
        return {};
    }

    std::expected<void, ngen::Error> RenderGraph::execute(rhi::CommandList &commands)
    {
        if (auto compiled = compileInto(executed_); !compiled)
        {
            return compiled;
        }

        // Nothing is recorded unless every pass can be: no device has an image behind a TestImage.
        const std::vector<size_t> &order = executed_.order;
        const auto onDeviceImage = [this](const ResourceId id) {
            return kindTraits(resources_[id.index].target).deviceImage;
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
            const CompiledPass &pass = executed_.graph.passes[i];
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
