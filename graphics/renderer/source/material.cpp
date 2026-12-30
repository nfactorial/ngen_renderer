// Spec: material-store. Behaviour changes go through it.
#include <ngen/renderer/material.h>

#include "device_resources.h"
#include "parameter_storage.h"
#include "vertex_input.h"

#include <algorithm>
#include <bit>
#include <memory>
#include <string>
#include <utility>
#include <variant>

namespace ngen::renderer
{
    namespace
    {
        // The forward shader's push constants: the 64-byte world matrix then the 48-byte packed light set.
        constexpr uint32_t kPushConstantSize = 112;

        // The forward shader's specialization constant ids.
        constexpr uint32_t kAlphaTestConstant = 0;
        constexpr uint32_t kAlphaCutoffConstant = 1;
        constexpr uint32_t kAlphaFadesConstant = 2;

        // The forward shader's alphaTest values: keep every pixel, discard those below the cutoff, or output coverage
        // for alpha-to-coverage.
        constexpr uint32_t kAlphaTestOff = 0;
        constexpr uint32_t kAlphaTestDiscard = 1;
        constexpr uint32_t kAlphaTestCoverage = 2;

        // What a material's blend mode decides of its pipeline; the defaults are Opaque's.
        struct BlendState
        {
            rhi::BlendMode blend = rhi::BlendMode::Opaque;
            uint32_t alphaTest = kAlphaTestOff;
            bool alphaFades = false;
            // Whether depth is written when the description leaves depthWrite unset.
            bool writesDepth = true;
        };

        // The samples per pixel of a target, the swap chain's being the device's. One overload each, so an alternative
        // added to the RHI is a compile error here.
        uint32_t samplesOf(const rhi::SwapChainTarget &, const uint32_t swapChainSamples)
        {
            return swapChainSamples;
        }

        uint32_t samplesOf(const rhi::TextureTarget &target, const uint32_t)
        {
            return target.sampleCount;
        }

        BlendState blendState(const MaterialDescription &description, const uint32_t sampleCount)
        {
            BlendState state;
            switch (description.blend)
            {
            case MaterialBlend::Opaque:
                break;
            case MaterialBlend::Masked:
                state.alphaTest =
                    description.alphaToCoverage && sampleCount > 1 ? kAlphaTestCoverage : kAlphaTestDiscard;
                break;
            case MaterialBlend::Premultiplied:
                state = {rhi::BlendMode::Premultiplied, kAlphaTestOff, true, false};
                break;
            case MaterialBlend::Additive:
                state = {rhi::BlendMode::Additive, kAlphaTestOff, true, false};
                break;
            case MaterialBlend::Multiply:
                state = {rhi::BlendMode::Multiply, kAlphaTestOff, false, false};
                break;
            }
            return state;
        }

        std::unexpected<ngen::Error> invalid(std::string message)
        {
            return std::unexpected(ngen::makeError(ngen::ErrorCode::InvalidArgument, std::move(message)));
        }

        // The binding kind each alternative of a BoundResource is bound as. One overload each, so an alternative added
        // to the RHI is a compile error here.
        rhi::BindingKind bindingKind(const rhi::BufferHandle &)
        {
            return rhi::BindingKind::StorageBuffer;
        }

        rhi::BindingKind bindingKind(const rhi::BufferRange &)
        {
            return rhi::BindingKind::StorageBuffer;
        }

        rhi::BindingKind bindingKind(const rhi::TexelBuffer &)
        {
            return rhi::BindingKind::TexelBuffer;
        }

        rhi::BindingKind bindingKind(const rhi::TextureHandle &)
        {
            return rhi::BindingKind::SampledTexture;
        }

        rhi::BindingKind bindingKind(const rhi::SamplerHandle &)
        {
            return rhi::BindingKind::Sampler;
        }

        rhi::BindingKind elementKind(const rhi::BoundResource &element)
        {
            return std::visit([](const auto &bound) { return bindingKind(bound); }, element);
        }

        // `call` begins the message.
        [[nodiscard]] std::expected<void, ngen::Error> validateSpirv(const std::span<const std::byte> spirv,
                                                                     const std::string &call)
        {
            if (spirv.empty() || spirv.size() % 4 != 0)
            {
                return invalid(call + ": spirv is empty or its size is not a multiple of 4");
            }
            return {};
        }

        // Each entry has elements, all of one kind, and the default dimension unless they are textures. `call` begins
        // the message.
        [[nodiscard]] std::expected<void, ngen::Error> validate(const std::span<const MaterialResource> resources,
                                                                const std::string &call)
        {
            for (size_t i = 0; i < resources.size(); ++i)
            {
                const MaterialResource &resource = resources[i];
                const std::string name = call + ": resources[" + std::to_string(i) + "]";
                if (resource.elements.empty())
                {
                    return invalid(name + " has no elements");
                }
                const rhi::BindingKind kind = elementKind(resource.elements.front());
                if (!std::ranges::all_of(resource.elements, [kind](const rhi::BoundResource &element) {
                        return elementKind(element) == kind;
                    }))
                {
                    return invalid(name + " holds elements of more than one kind");
                }
                if (kind != rhi::BindingKind::SampledTexture && resource.dimension != MaterialResource{}.dimension)
                {
                    return invalid(name + " has a dimension, and its elements are not textures");
                }
            }
            return {};
        }

        // MaterialStore::groupLayout's, from the parts an instance also has. The resources have passed validate.
        rhi::BindGroupLayout materialLayout(const bool hasParameters, const std::span<const MaterialResource> resources)
        {
            rhi::BindGroupLayout layout;
            if (hasParameters)
            {
                layout.bindings.push_back({0, rhi::BindingKind::UniformBuffer});
            }
            for (size_t i = 0; i < resources.size(); ++i)
            {
                const MaterialResource &resource = resources[i];
                layout.bindings.push_back({materialResourceBinding(i, hasParameters),
                                           elementKind(resource.elements.front()),
                                           static_cast<uint32_t>(resource.elements.size()), resource.dimension});
            }
            return layout;
        }

        // `stageLists` is not empty, names each list once, and names only lists there is a target for.
        [[nodiscard]] std::expected<void, ngen::Error> validate(const std::span<const StageListId> stageLists,
                                                                const size_t targetCount)
        {
            if (stageLists.empty())
            {
                return invalid("create: stageLists is empty");
            }
            for (size_t i = 0; i < stageLists.size(); ++i)
            {
                const std::string name = "create: stageLists names list " + std::to_string(stageLists[i].index);
                if (std::ranges::find(stageLists.first(i), stageLists[i]) != stageLists.first(i).end())
                {
                    return invalid(name + " twice");
                }
                if (stageLists[i].index >= targetCount)
                {
                    return invalid(name + ", which the store has no target for");
                }
            }
            return {};
        }

        [[nodiscard]] std::expected<void, ngen::Error> validate(const MaterialDescription &description,
                                                                const size_t targetCount)
        {
            if (auto valid = validateSpirv(description.spirv, "create"); !valid)
            {
                return valid;
            }
            if (description.parameters.size() % 16 != 0 || description.parameters.size() > kMaxParameterBytes)
            {
                return invalid("create: parameters holds " + std::to_string(description.parameters.size()) +
                               " bytes, which is not a multiple of 16 or is above " +
                               std::to_string(kMaxParameterBytes));
            }
            if (auto valid = validate(description.resources, "create"); !valid)
            {
                return valid;
            }
            // Written so that NaN, which compares false with everything, is refused.
            if (!(description.cutoff >= 0.0f && description.cutoff <= 1.0f))
            {
                return invalid("create: cutoff is " + std::to_string(description.cutoff) + ", not from 0 to 1");
            }
            if (description.alphaToCoverage && description.blend != MaterialBlend::Masked)
            {
                return invalid("create: alphaToCoverage is set for a blend other than Masked");
            }
            return validate(description.stageLists, targetCount);
        }

        // One pipeline a material is drawn with: its blend state, the targets it draws to, each once, and the stage
        // lists drawn with it.
        struct PipelineVariant
        {
            BlendState state;
            std::vector<rhi::PipelineTarget> targets;
            std::vector<StageListId> stageLists;
        };

        // The pipelines the description's stage lists need. Lists share one unless their targets' sample counts give
        // different alphaTests. The description has passed validate.
        std::vector<PipelineVariant> pipelineVariants(const MaterialDescription &description,
                                                      const std::span<const rhi::PipelineTarget> targets,
                                                      const uint32_t swapChainSamples)
        {
            std::vector<PipelineVariant> variants;
            for (const StageListId list : description.stageLists)
            {
                const rhi::PipelineTarget &target = targets[list.index];
                const uint32_t samples = std::visit(
                    [swapChainSamples](const auto &drawn) { return samplesOf(drawn, swapChainSamples); }, target);
                const BlendState state = blendState(description, samples);
                auto variant = std::ranges::find_if(variants, [&state](const PipelineVariant &made) {
                    return made.state.alphaTest == state.alphaTest;
                });
                if (variant == variants.end())
                {
                    variant = variants.insert(variant, {state, {}, {}});
                }
                if (std::ranges::find(variant->targets, target) == variant->targets.end())
                {
                    variant->targets.push_back(target);
                }
                variant->stageLists.push_back(list);
            }
            return variants;
        }

        // The variant's pipeline, its entry points naming no shader yet.
        rhi::GraphicsPipelineDescription pipelineDescription(const MaterialDescription &description,
                                                             const rhi::BindGroupLayout &frameLayout,
                                                             const rhi::BindGroupLayout &passLayout,
                                                             const rhi::BindGroupLayout &materialLayout,
                                                             const PipelineVariant &variant)
        {
            const BlendState &state = variant.state;
            rhi::GraphicsPipelineDescription pipeline;
            pipeline.vertex = {{}, "vertexMain"};
            pipeline.fragment = {{},
                                 "fragmentMain",
                                 {{kAlphaTestConstant, state.alphaTest},
                                  {kAlphaCutoffConstant, std::bit_cast<uint32_t>(description.cutoff)},
                                  {kAlphaFadesConstant, state.alphaFades ? 1u : 0u}}};
            VertexInput input = vertexInput(description.vertexLayout);
            pipeline.bindings = std::move(input.bindings);
            pipeline.attributes = std::move(input.attributes);
            pipeline.topology = rhi::Topology::TriangleList;
            pipeline.cull = description.cull;
            pipeline.frontFace = description.frontFace;
            pipeline.blend = state.blend;
            pipeline.alphaToCoverage = state.alphaTest == kAlphaTestCoverage;
            pipeline.groups[static_cast<size_t>(rhi::BindingSlot::Frame)] = frameLayout;
            pipeline.groups[static_cast<size_t>(rhi::BindingSlot::Pass)] = passLayout;
            pipeline.groups[static_cast<size_t>(rhi::BindingSlot::Material)] = materialLayout;
            pipeline.pushConstantSize = kPushConstantSize;
            if (description.depth)
            {
                // A pipeline in a pass with depth must use depth, so one that isn't to be hidden passes every test.
                pipeline.depth = {true, description.depthWrite.value_or(state.writesDepth),
                                  description.depthTest ? rhi::CompareOp::Greater : rhi::CompareOp::Always};
            }
            pipeline.targets = variant.targets;
            return pipeline;
        }

        // One pipeline of a program: what it is made from, the shader aside, and the stage lists drawn with it.
        struct ProgramPipeline
        {
            rhi::GraphicsPipelineDescription description;
            std::vector<StageListId> stageLists;
        };

        // A shader and the pipelines made from it.
        struct CompiledProgram
        {
            DeviceResources resources;
            // By stage list index; null for a list the material doesn't name.
            std::vector<rhi::PipelineHandle> pipelines;
        };

        // Creates the shader, then each pipeline in order, with `listCount` stage lists to give pipelines for. A step
        // that fails destroys what was created and returns the device's error.
        [[nodiscard]] std::expected<CompiledProgram, ngen::Error> compile(
            rhi::Device &device, const std::span<const std::byte> spirv,
            const std::span<const ProgramPipeline> pipelines, const size_t listCount)
        {
            // Owns what is created, so an early return destroys it; room is reserved before each handle is created so
            // recording it cannot fail and leak it.
            CompiledProgram compiled{DeviceResources(device), std::vector<rhi::PipelineHandle>(listCount)};
            compiled.resources.reserve({.pipelines = pipelines.size(), .shaders = 1});

            auto shader = device.createShader(rhi::ShaderDescription{spirv});
            if (!shader)
            {
                return std::unexpected(std::move(shader.error()));
            }
            compiled.resources.add(*shader);

            for (const ProgramPipeline &made : pipelines)
            {
                rhi::GraphicsPipelineDescription description = made.description;
                description.vertex.shader = *shader;
                description.fragment.shader = *shader;
                auto pipeline = device.createPipeline(description);
                if (!pipeline)
                {
                    return std::unexpected(std::move(pipeline.error()));
                }
                compiled.resources.add(*pipeline);
                for (const StageListId list : made.stageLists)
                {
                    compiled.pipelines[list.index] = *pipeline;
                }
            }
            return compiled;
        }

        // A material's place in the parameter storage, released when it is destroyed. A default-constructed or
        // moved-from one holds no place.
        class ParameterPlace
        {
        public:
            ParameterPlace() = default;
            ParameterPlace(ParameterStorage &storage, const rhi::BufferRange range) : storage_(&storage), range_(range)
            {
            }
            ~ParameterPlace()
            {
                release();
            }
            ParameterPlace(const ParameterPlace &) = delete;
            ParameterPlace &operator=(const ParameterPlace &) = delete;
            ParameterPlace(ParameterPlace &&other) noexcept
                : storage_(std::exchange(other.storage_, nullptr)), range_(std::exchange(other.range_, {}))
            {
            }
            ParameterPlace &operator=(ParameterPlace &&other) noexcept
            {
                if (this != &other)
                {
                    release();
                    storage_ = std::exchange(other.storage_, nullptr);
                    range_ = std::exchange(other.range_, {});
                }
                return *this;
            }

            [[nodiscard]] const rhi::BufferRange &range() const
            {
                return range_;
            }

        private:
            void release()
            {
                if (storage_ != nullptr)
                {
                    storage_->release(range_);
                }
            }

            ParameterStorage *storage_ = nullptr;
            rhi::BufferRange range_;
        };
    } // namespace

    struct MaterialStore::Impl
    {
        // What a material and its instances share: the shader and pipelines, what the pipelines are made from, the
        // shape of each one's group, the vertex layout the pipelines read, which materials those are and what the shader
        // was built from.
        struct Program
        {
            CompiledProgram compiled;
            // In the order they are made.
            std::vector<ProgramPipeline> pipelines;
            // The live materials sharing this, in the order made, whose bindings change when its shader is replaced.
            std::vector<MaterialHandle> materials;
            rhi::BindGroupLayout layout;
            size_t parameterBytes = 0;
            VertexLayout vertexLayout = VertexLayout::OneUvSet;
            MaterialBuild build;
        };

        // One material: its place in the parameter storage, its share of a program, its group on the device and the
        // handles a draw in each stage list binds. Given up in the reverse order: the group, the program when it was the
        // last to share it, then the place.
        struct Material
        {
            ParameterPlace parameters;
            std::shared_ptr<Program> program;
            DeviceResources group;
            // By stage list index, as the program's compiled pipelines are.
            std::vector<MaterialBinding> bindings;
        };

        Impl(rhi::Device &owner, rhi::BindGroupLayout frame, rhi::BindGroupLayout pass,
             std::vector<rhi::PipelineTarget> drawnTo)
            : device(owner), frameLayout(std::move(frame)), passLayout(std::move(pass)), targets(std::move(drawnTo)),
              parameters(owner)
        {
        }

        // Stores the parameters (when there are any), creates the bind group (when the program's layout is not empty)
        // and records the material. A failing step gives up what this call took, and its share of the program.
        // `values` and `resources` are those the program's layout was made for, or give the same one.
        [[nodiscard]] std::expected<MaterialHandle, ngen::Error> add(std::shared_ptr<Program> program,
                                                                     const std::span<const std::byte> values,
                                                                     const std::span<const MaterialResource> resources)
        {
            // The material owns what it takes and creates, so an early return gives it all up.
            Material material{{}, std::move(program), DeviceResources(device), {}};
            for (const rhi::PipelineHandle pipeline : material.program->compiled.pipelines)
            {
                material.bindings.push_back({pipeline, {}, material.program->vertexLayout});
            }
            material.group.reserve({.groups = 1});

            const bool hasParameters = !values.empty();
            if (hasParameters)
            {
                auto range = parameters.store(values);
                if (!range)
                {
                    return std::unexpected(std::move(range.error()));
                }
                material.parameters = ParameterPlace(parameters, *range);
            }

            if (!material.program->layout.bindings.empty())
            {
                rhi::BindGroupDescription group;
                group.layout = material.program->layout;
                if (hasParameters)
                {
                    group.entries.push_back({0, material.parameters.range()});
                }
                for (size_t i = 0; i < resources.size(); ++i)
                {
                    const std::vector<rhi::BoundResource> &elements = resources[i].elements;
                    for (uint32_t element = 0; element < elements.size(); ++element)
                    {
                        group.entries.push_back(
                            {materialResourceBinding(i, hasParameters), elements[element], element});
                    }
                }
                auto created = device.createBindGroup(group);
                if (!created)
                {
                    return std::unexpected(std::move(created.error()));
                }
                material.group.add(*created);
                for (MaterialBinding &binding : material.bindings)
                {
                    binding.group = *created;
                }
            }

            Program &shared = *material.program;
            const MaterialHandle handle = materials.insert(std::move(material));
            shared.materials.push_back(handle);
            return handle;
        }

        rhi::Device &device;
        rhi::BindGroupLayout frameLayout;
        rhi::BindGroupLayout passLayout;
        // What each stage list draws to, by its index.
        std::vector<rhi::PipelineTarget> targets;
        // Declared before the materials, so it outlives their places and its pages outlive their groups.
        ParameterStorage parameters;
        rhi::HandlePool<MaterialTag, Material> materials;
        // The programs with a live material that were created with a build, in the order created.
        std::vector<const Program *> builtPrograms;
    };

    MaterialStore::MaterialStore(rhi::Device &device, rhi::BindGroupLayout frameLayout,
                                 rhi::BindGroupLayout passLayout, std::vector<rhi::PipelineTarget> targets)
        : impl_(std::make_unique<Impl>(device, std::move(frameLayout), std::move(passLayout), std::move(targets)))
    {
    }

    MaterialStore::~MaterialStore() = default;
    MaterialStore::MaterialStore(MaterialStore &&other) noexcept = default;
    MaterialStore &MaterialStore::operator=(MaterialStore &&other) noexcept = default;

    std::expected<MaterialHandle, ngen::Error> MaterialStore::create(const MaterialDescription &description)
    {
        if (auto valid = validate(description, impl_->targets.size()); !valid)
        {
            return std::unexpected(std::move(valid.error()));
        }

        rhi::Device &device = impl_->device;
        const rhi::BindGroupLayout layout = groupLayout(description);
        std::vector<ProgramPipeline> pipelines;
        for (PipelineVariant &variant : pipelineVariants(description, impl_->targets, device.sampleCount()))
        {
            pipelines.push_back(
                {pipelineDescription(description, impl_->frameLayout, impl_->passLayout, layout, variant),
                 std::move(variant.stageLists)});
        }
        auto compiled = compile(device, description.spirv, pipelines, impl_->targets.size());
        if (!compiled)
        {
            return std::unexpected(std::move(compiled.error()));
        }

        const auto program = std::make_shared<Impl::Program>(Impl::Program{std::move(*compiled), std::move(pipelines),
                                                                           {}, layout, description.parameters.size(),
                                                                           description.vertexLayout, description.build});
        auto material = impl_->add(program, description.parameters, description.resources);
        if (material && !description.build.source.material.empty())
        {
            impl_->builtPrograms.push_back(program.get());
        }
        return material;
    }

    std::expected<MaterialHandle, ngen::Error> MaterialStore::createInstance(
        const MaterialHandle base, const MaterialInstanceDescription &description)
    {
        const Impl::Material *const found = impl_->materials.get(base);
        if (found == nullptr)
        {
            return invalid("createInstance: base is a null or destroyed material");
        }
        // Copied out, because adding a material may move the one found.
        const std::shared_ptr<Impl::Program> program = found->program;
        if (description.parameters.size() != program->parameterBytes)
        {
            return invalid("createInstance: parameters holds " + std::to_string(description.parameters.size()) +
                           " bytes, not " + std::to_string(program->parameterBytes));
        }
        if (auto valid = validate(description.resources, "createInstance"); !valid)
        {
            return std::unexpected(std::move(valid.error()));
        }
        if (materialLayout(!description.parameters.empty(), description.resources) != program->layout)
        {
            return invalid("createInstance: resources give another group layout than base's: their number, or an "
                           "entry's kind, array size or dimension, differs");
        }
        return impl_->add(program, description.parameters, description.resources);
    }

    void MaterialStore::destroy(const MaterialHandle material)
    {
        if (const Impl::Material *const found = impl_->materials.get(material))
        {
            Impl::Program &program = *found->program;
            std::erase(program.materials, material);
            if (program.materials.empty())
            {
                std::erase(impl_->builtPrograms, &program);
            }
        }
        // Removing the material from the pool destroys it: its group, its program if no other material shares it, then
        // its parameter place.
        impl_->materials.remove(material);
    }

    bool MaterialStore::contains(const MaterialHandle material) const
    {
        return impl_ != nullptr && impl_->materials.get(material) != nullptr;
    }

    std::expected<void, ngen::Error> MaterialStore::replaceShader(const MaterialHandle material,
                                                                  const std::span<const std::byte> spirv)
    {
        const Impl::Material *const found = impl_->materials.get(material);
        if (found == nullptr)
        {
            return invalid("replaceShader: material is a null or destroyed material");
        }
        if (auto valid = validateSpirv(spirv, "replaceShader"); !valid)
        {
            return valid;
        }

        Impl::Program &program = *found->program;
        auto compiled = compile(impl_->device, spirv, program.pipelines, impl_->targets.size());
        if (!compiled)
        {
            return std::unexpected(std::move(compiled.error()));
        }

        // Nothing from here on can fail, so every material sharing the program changes over together.
        for (const MaterialHandle sharing : program.materials)
        {
            std::vector<MaterialBinding> &bindings = impl_->materials.get(sharing)->bindings;
            for (size_t list = 0; list < bindings.size(); ++list)
            {
                bindings[list].pipeline = compiled->pipelines[list];
            }
        }
        // Destroys the old pipelines and then the old shader.
        program.compiled = std::move(*compiled);
        return {};
    }

    const MaterialBinding *MaterialStore::find(const MaterialHandle material, const StageListId stageList) const
    {
        const Impl::Material *const found = impl_ != nullptr ? impl_->materials.get(material) : nullptr;
        if (found == nullptr || stageList.index >= found->bindings.size() ||
            found->bindings[stageList.index].pipeline.isNull())
        {
            return nullptr;
        }
        return &found->bindings[stageList.index];
    }

    size_t MaterialStore::size() const
    {
        return impl_ != nullptr ? impl_->materials.size() : 0;
    }

    std::vector<BuiltMaterial> MaterialStore::builtMaterials() const
    {
        std::vector<BuiltMaterial> built;
        if (impl_ != nullptr)
        {
            for (const Impl::Program *const program : impl_->builtPrograms)
            {
                built.push_back({program->materials.front(), program->build});
            }
        }
        return built;
    }

    rhi::BindGroupLayout MaterialStore::groupLayout(const MaterialDescription &description)
    {
        return materialLayout(!description.parameters.empty(), description.resources);
    }
} // namespace ngen::renderer
