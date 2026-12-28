// Spec: render-graph. Behaviour changes go through it.
#include <ngen/renderer/render_graph.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <numeric>
#include <optional>
#include <span>
#include <string>
#include <string_view>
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

        std::unexpected<ngen::Error> invalid(const std::string_view pass, const std::string &reason)
        {
            return std::unexpected(ngen::makeError(ngen::ErrorCode::InvalidArgument,
                                                   "pass \"" + std::string(pass) + "\": " + reason));
        }
    } // namespace

    RenderGraph::RenderGraph(const GraphLimits &limits)
        : limits_(limits), executed_(compilationFor(limits.passes, limits.imports))
    {
        resources_.reserve(limits.imports);
        passes_.reserve(limits.passes);
        reads_.reserve(limits.reads);
        names_.reserve(limits.nameBytes);
    }

    RenderGraph::RenderGraph(RenderGraph &&other) noexcept
        : limits_(std::exchange(other.limits_, {0, 0, 0, 0})),
          given_(std::exchange(other.given_, {})),
          resources_(std::exchange(other.resources_, {})),
          passes_(std::exchange(other.passes_, {})),
          reads_(std::exchange(other.reads_, {})),
          names_(std::exchange(other.names_, {})),
          executed_(std::exchange(other.executed_, {}))
    {
    }

    RenderGraph &RenderGraph::operator=(RenderGraph &&other) noexcept
    {
        if (this != &other)
        {
            limits_ = std::exchange(other.limits_, {0, 0, 0, 0});
            given_ = std::exchange(other.given_, {});
            resources_ = std::exchange(other.resources_, {});
            passes_ = std::exchange(other.passes_, {});
            reads_ = std::exchange(other.reads_, {});
            names_ = std::exchange(other.names_, {});
            executed_ = std::exchange(other.executed_, {});
        }
        return *this;
    }

    RenderGraph::Compilation RenderGraph::compilationFor(const size_t passes, const size_t imports)
    {
        Compilation compilation;
        compilation.tracks.reserve(imports);
        compilation.order.reserve(passes);
        compilation.commands.reserve(passes);
        // A pass has a barrier for its colour target, one for its depth target, and one for each read of a resource
        // that was imported or written since it was last read: at most one for each import and two for each pass, over
        // all the frame's reads.
        compilation.barriers.reserve(4 * passes + imports);
        return compilation;
    }

    ResourceId RenderGraph::importTarget(const rhi::BarrierTarget target, const rhi::ResourceState current)
    {
        ++given_.imports;
        if (given_.imports > limits_.imports)
        {
            return ResourceId{UINT32_MAX};
        }
        resources_.push_back({target, current});
        return ResourceId{static_cast<uint32_t>(resources_.size() - 1)};
    }

    void RenderGraph::addPass(const PassDescription &pass)
    {
        ++given_.passes;
        given_.reads += pass.reads.size();
        given_.nameBytes += pass.name.size();
        if (given_.passes > limits_.passes || given_.reads > limits_.reads || given_.nameBytes > limits_.nameBytes)
        {
            return;
        }
        passes_.push_back({.name = {names_.size(), pass.name.size()},
                           .order = pass.order,
                           .color = pass.color,
                           .depth = pass.depth,
                           .reads = {reads_.size(), pass.reads.size()},
                           .record = pass.record});
        names_.append(pass.name);
        reads_.insert(reads_.end(), pass.reads.begin(), pass.reads.end());
    }

    void RenderGraph::clear()
    {
        given_ = {};
        resources_.clear();
        passes_.clear();
        reads_.clear();
        names_.clear();
    }

    std::string_view RenderGraph::nameOf(const Pass &pass) const
    {
        return std::string_view(names_).substr(pass.name.first, pass.name.count);
    }

    std::span<const ResourceId> RenderGraph::readsOf(const Pass &pass) const
    {
        return std::span(reads_).subspan(pass.reads.first, pass.reads.count);
    }

    std::expected<CompiledGraph, ngen::Error> RenderGraph::compile() const
    {
        Compilation compilation = compilationFor(passes_.size(), resources_.size());
        if (auto compiled = compileInto(compilation); !compiled)
        {
            return std::unexpected(std::move(compiled.error()));
        }
        CompiledGraph graph;
        graph.passes.reserve(compilation.commands.size());
        for (size_t position = 0; position < compilation.commands.size(); ++position)
        {
            const PassCommands &commands = compilation.commands[position];
            const std::span<const rhi::Barrier> barriers = compilation.barriersOf(commands);
            graph.passes.push_back({std::string(nameOf(passes_[compilation.order[position]])),
                                    {barriers.begin(), barriers.end()},
                                    commands.colorTarget,
                                    commands.depthTarget});
        }
        return graph;
    }

    std::expected<void, ngen::Error> RenderGraph::checkLimits() const
    {
        struct Amount
        {
            size_t given;
            size_t limit;
            const char *what;
        };
        const std::array<Amount, 4> amounts{{{given_.passes, limits_.passes, "passes"},
                                             {given_.imports, limits_.imports, "imports"},
                                             {given_.reads, limits_.reads, "reads"},
                                             {given_.nameBytes, limits_.nameBytes, "bytes of pass names"}}};
        for (const Amount &amount : amounts)
        {
            if (amount.given > amount.limit)
            {
                return std::unexpected(ngen::makeError(
                    ngen::ErrorCode::InvalidArgument, "compile: the graph was given " + std::to_string(amount.given) +
                                                          " " + amount.what + ", above its limit of " +
                                                          std::to_string(amount.limit)));
            }
        }
        return {};
    }

    std::expected<void, ngen::Error> RenderGraph::trackImports(Compilation &compilation) const
    {
        // A null texture is refused, because a null texture in a compiled target means the swap chain's image, and so
        // is a second import, because one image has one state track.
        std::vector<ResourceTrack> &tracks = compilation.tracks;
        tracks.clear();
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
                    "compile: " + rhi::barrierTargetSpelling(resource.target) + " is imported twice"));
            }
            tracks.push_back({resource.target, resource.state});
        }
        return {};
    }

    std::expected<void, ngen::Error> RenderGraph::validatePass(const Compilation &compilation,
                                                               const size_t position) const
    {
        const std::vector<ResourceTrack> &tracks = compilation.tracks;
        const size_t index = compilation.order[position];
        const Pass &pass = passes_[index];
        const std::string_view name = nameOf(pass);
        const auto issued = [&tracks](const ResourceId id) { return id.index < tracks.size(); };

        if (name.empty())
        {
            return invalid("#" + std::to_string(index), "name is empty");
        }
        // Compared one by one: a set would allocate for each name.
        const auto earlier = std::span(compilation.order).first(position);
        if (std::ranges::any_of(earlier, [&](const size_t other) { return nameOf(passes_[other]) == name; }))
        {
            return invalid(name, "name is used by more than one pass");
        }
        if (!issued(pass.color.target))
        {
            return invalid(name, "color.target is not a resource of this graph");
        }
        const rhi::BarrierTargetTraits color = rhi::barrierTargetTraits(tracks[pass.color.target.index].target);
        if (!color.colorRenderable)
        {
            return invalid(name,
                           std::string("color.target is ") + color.name + ", which cannot be rendered to as colour");
        }
        if (pass.depth)
        {
            const DepthWrite &depth = *pass.depth;
            if (!issued(depth.target))
            {
                return invalid(name, "depth.target is not a resource of this graph");
            }
            const rhi::BarrierTargetTraits traits = rhi::barrierTargetTraits(tracks[depth.target.index].target);
            if (!traits.depthRenderable)
            {
                return invalid(name, std::string("depth.target is ") + traits.name +
                                         ", which cannot be rendered to as depth");
            }
            if (depth.target == pass.color.target)
            {
                return invalid(name, "depth.target is the pass's own colour target");
            }
            if (!std::isfinite(depth.clearDepth) || depth.clearDepth < 0 || depth.clearDepth > 1)
            {
                return invalid(name, "depth.clearDepth is not a finite value from 0 to 1");
            }
        }
        for (const ResourceId read : readsOf(pass))
        {
            if (!issued(read))
            {
                return invalid(name, "reads names a resource not in this graph");
            }
            if (read == pass.color.target)
            {
                return invalid(name, "reads its own colour target");
            }
            if (pass.depth && read == pass.depth->target)
            {
                return invalid(name, "reads its own depth target");
            }
            if (!tracks[read.index].hasDefinedContents())
            {
                return invalid(name, "reads a resource with no defined contents");
            }
            const rhi::BarrierTargetTraits traits = rhi::barrierTargetTraits(tracks[read.index].target);
            if (!traits.shaderReadable)
            {
                return invalid(name, std::string("reads ") + traits.name + ", which shaders cannot read");
            }
        }
        return {};
    }

    std::expected<void, ngen::Error> RenderGraph::compileInto(Compilation &compilation) const
    {
        if (auto within = checkLimits(); !within)
        {
            return within;
        }
        if (auto tracked = trackImports(compilation); !tracked)
        {
            return tracked;
        }
        std::vector<ResourceTrack> &tracks = compilation.tracks;
        std::vector<size_t> &order = compilation.order;
        std::vector<PassCommands> &commands = compilation.commands;
        std::vector<rhi::Barrier> &barriers = compilation.barriers;

        // Passes with equal order keep the order added. The index settles it, rather than a stable sort, which
        // allocates a buffer for longer inputs.
        order.resize(passes_.size());
        std::iota(order.begin(), order.end(), size_t{0});
        std::ranges::sort(order, {}, [this](const size_t i) { return std::pair(passes_[i].order, i); });

        // Called for every use of a resource. The first use after a depth pass decides that pass's depth store: Store
        // when this use needs the contents. Uses after it don't change the decision.
        const auto settleDepthStore = [&commands](std::optional<size_t> &openDepthPass, const bool needsContents) {
            if (needsContents && openDepthPass)
            {
                commands[*openDepthPass].depthTarget->store = rhi::StoreOp::Store;
            }
            openDepthPass.reset();
        };

        commands.clear();
        barriers.clear();
        for (size_t position = 0; position < order.size(); ++position)
        {
            if (auto valid = validatePass(compilation, position); !valid)
            {
                return valid;
            }
            const Pass &pass = passes_[order[position]];
            PassCommands &compiled = commands.emplace_back();
            compiled.barriers.first = barriers.size();

            ResourceTrack &color = tracks[pass.color.target.index];
            if (color.state != rhi::ResourceState::ColorAttachment || color.written)
            {
                barriers.push_back({color.target, color.state, rhi::ResourceState::ColorAttachment});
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
            settleDepthStore(color.openDepthPass, compiled.colorTarget.load == rhi::LoadOp::Load);
            color.state = rhi::ResourceState::ColorAttachment;
            color.written = true;

            if (pass.depth)
            {
                ResourceTrack &depth = tracks[pass.depth->target.index];
                if (depth.state != rhi::ResourceState::DepthAttachment || depth.written)
                {
                    barriers.push_back({depth.target, depth.state, rhi::ResourceState::DepthAttachment});
                }

                // The first use in the frame clears, whatever state the image was imported in, and so does a pass that
                // asks to; contents are stored only when the next pass to use the image needs them.
                const rhi::LoadOp load =
                    pass.depth->clear || !depth.usedAsDepth ? rhi::LoadOp::Clear : rhi::LoadOp::Load;
                compiled.depthTarget = rhi::DepthTarget{load, rhi::StoreOp::DontCare, pass.depth->clearDepth,
                                                        namedTexture(depth.target)};
                settleDepthStore(depth.openDepthPass, load == rhi::LoadOp::Load);
                depth.usedAsDepth = true;
                depth.openDepthPass = position;
                depth.state = rhi::ResourceState::DepthAttachment;
                depth.written = true;
            }

            for (const ResourceId read : readsOf(pass))
            {
                ResourceTrack &track = tracks[read.index];
                settleDepthStore(track.openDepthPass, true);
                if (track.state != rhi::ResourceState::ShaderRead)
                {
                    barriers.push_back({track.target, track.state, rhi::ResourceState::ShaderRead});
                }
                track.state = rhi::ResourceState::ShaderRead;
                track.written = false;
            }
            compiled.barriers.count = barriers.size() - compiled.barriers.first;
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
        const auto onDeviceImage = [this](const ResourceId id) {
            return rhi::barrierTargetTraits(resources_[id.index].target).deviceImage;
        };
        for (const size_t index : executed_.order)
        {
            const Pass &pass = passes_[index];
            if (!onDeviceImage(pass.color.target) || (pass.depth && !onDeviceImage(pass.depth->target)) ||
                !std::ranges::all_of(readsOf(pass), onDeviceImage))
            {
                return invalid(nameOf(pass),
                               "writes, reads or uses as depth a TestImage, which no device has an image behind");
            }
        }

        for (size_t position = 0; position < executed_.order.size(); ++position)
        {
            const PassCommands &compiled = executed_.commands[position];
            for (const rhi::Barrier &barrier : executed_.barriersOf(compiled))
            {
                commands.barrier(barrier);
            }
            commands.beginRendering(compiled.colorTarget, compiled.depthTarget ? &*compiled.depthTarget : nullptr);
            if (const auto &record = passes_[executed_.order[position]].record)
            {
                record(commands);
            }
            commands.endRendering();
        }
        return {};
    }
} // namespace ngen::renderer
