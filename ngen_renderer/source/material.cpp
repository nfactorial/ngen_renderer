// Spec: material-store. Behaviour changes go through it.
#include <ngen/renderer/material.h>

#include "device_resources.h"
#include "parameter_storage.h"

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

        // The forward shader's vertex layouts: one interleaved binding 0 of position, normal, tangent (with the
        // bitangent's sign in w), uv0 and, with two UV sets, uv1.
        constexpr uint32_t kOneUvSetStride = 48;
        constexpr uint32_t kTwoUvSetsStride = 56;
        constexpr uint32_t kUv0Offset = 40;
        constexpr uint32_t kUv1Offset = 48;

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

        [[nodiscard]] std::expected<void, ngen::Error> validate(const MaterialDescription &description)
        {
            if (description.spirv.empty() || description.spirv.size() % 4 != 0)
            {
                return invalid("create: spirv is empty or its size is not a multiple of 4");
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
            return {};
        }

        rhi::GraphicsPipelineDescription pipelineDescription(const rhi::ShaderHandle shader,
                                                             const MaterialDescription &description,
                                                             const rhi::BindGroupLayout &frameLayout,
                                                             const rhi::BindGroupLayout &passLayout,
                                                             const rhi::BindGroupLayout &materialLayout,
                                                             const uint32_t sampleCount)
        {
            const BlendState state = blendState(description, sampleCount);
            rhi::GraphicsPipelineDescription pipeline;
            pipeline.vertex = {shader, "vertexMain"};
            pipeline.fragment = {shader,
                                 "fragmentMain",
                                 {{kAlphaTestConstant, state.alphaTest},
                                  {kAlphaCutoffConstant, std::bit_cast<uint32_t>(description.cutoff)},
                                  {kAlphaFadesConstant, state.alphaFades ? 1u : 0u}}};
            const bool twoUvSets = description.vertexLayout == VertexLayout::TwoUvSets;
            pipeline.bindings = {{0, twoUvSets ? kTwoUvSetsStride : kOneUvSetStride}};
            pipeline.attributes = {
                {0, 0, rhi::Format::R32G32B32Float, 0},     // position
                {1, 0, rhi::Format::R32G32B32Float, 12},    // normal
                {2, 0, rhi::Format::R32G32B32A32Float, 24}, // tangent
                {3, 0, rhi::Format::R32G32Float, kUv0Offset},
                // The vertex shader always reads uv1, so with one set it is fed uv0's bytes.
                {4, 0, rhi::Format::R32G32Float, twoUvSets ? kUv1Offset : kUv0Offset},
            };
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
            return pipeline;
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
        // What a material and its instances share: the shader and pipeline, the shape of each one's group and the vertex
        // layout the pipeline reads.
        struct Program
        {
            DeviceResources resources;
            rhi::PipelineHandle pipeline;
            rhi::BindGroupLayout layout;
            size_t parameterBytes = 0;
            VertexLayout vertexLayout = VertexLayout::OneUvSet;
        };

        // One material: its place in the parameter storage, its share of a program, its group on the device and the
        // handles a draw binds. Given up in the reverse order: the group, the program when it was the last to share
        // it, then the place.
        struct Material
        {
            ParameterPlace parameters;
            std::shared_ptr<const Program> program;
            DeviceResources group;
            MaterialBinding binding;
        };

        Impl(rhi::Device &owner, rhi::BindGroupLayout frame, rhi::BindGroupLayout pass)
            : device(owner), frameLayout(std::move(frame)), passLayout(std::move(pass)), parameters(owner)
        {
        }

        // Stores the parameters (when there are any), creates the bind group (when the program's layout is not empty)
        // and records the material. A failing step gives up what this call took, and its share of the program.
        // `values` and `resources` are those the program's layout was made for, or give the same one.
        [[nodiscard]] std::expected<MaterialHandle, ngen::Error> add(std::shared_ptr<const Program> program,
                                                                     const std::span<const std::byte> values,
                                                                     const std::span<const MaterialResource> resources)
        {
            const MaterialBinding binding{program->pipeline, {}, program->vertexLayout};
            // The material owns what it takes and creates, so an early return gives it all up.
            Material material{{}, std::move(program), DeviceResources(device), binding};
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
                material.binding.group = *created;
            }

            return materials.insert(std::move(material));
        }

        rhi::Device &device;
        rhi::BindGroupLayout frameLayout;
        rhi::BindGroupLayout passLayout;
        // Declared before the materials, so it outlives their places and its pages outlive their groups.
        ParameterStorage parameters;
        rhi::HandlePool<MaterialTag, Material> materials;
    };

    MaterialStore::MaterialStore(rhi::Device &device, rhi::BindGroupLayout frameLayout,
                                 rhi::BindGroupLayout passLayout)
        : impl_(std::make_unique<Impl>(device, std::move(frameLayout), std::move(passLayout)))
    {
    }

    MaterialStore::~MaterialStore() = default;
    MaterialStore::MaterialStore(MaterialStore &&other) noexcept = default;
    MaterialStore &MaterialStore::operator=(MaterialStore &&other) noexcept = default;

    std::expected<MaterialHandle, ngen::Error> MaterialStore::create(const MaterialDescription &description)
    {
        if (auto valid = validate(description); !valid)
        {
            return std::unexpected(std::move(valid.error()));
        }

        // The program owns what is created for it, so an early return destroys it; room is reserved before each handle
        // is created so recording it cannot fail and leak it.
        rhi::Device &device = impl_->device;
        const auto program = std::make_shared<Impl::Program>(Impl::Program{
            DeviceResources(device), {}, groupLayout(description), description.parameters.size(),
            description.vertexLayout});
        program->resources.reserve({.pipelines = 1, .shaders = 1});

        auto shader = device.createShader(rhi::ShaderDescription{description.spirv});
        if (!shader)
        {
            return std::unexpected(std::move(shader.error()));
        }
        program->resources.add(*shader);

        auto pipeline = device.createPipeline(pipelineDescription(
            *shader, description, impl_->frameLayout, impl_->passLayout, program->layout, device.sampleCount()));
        if (!pipeline)
        {
            return std::unexpected(std::move(pipeline.error()));
        }
        program->resources.add(*pipeline);
        program->pipeline = *pipeline;

        return impl_->add(program, description.parameters, description.resources);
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
        const std::shared_ptr<const Impl::Program> program = found->program;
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
        // Removing the material from the pool destroys it: its group, its program if no other material shares it, then
        // its parameter place.
        impl_->materials.remove(material);
    }

    const MaterialBinding *MaterialStore::find(const MaterialHandle material) const
    {
        const Impl::Material *const found = impl_ != nullptr ? impl_->materials.get(material) : nullptr;
        return found != nullptr ? &found->binding : nullptr;
    }

    size_t MaterialStore::size() const
    {
        return impl_ != nullptr ? impl_->materials.size() : 0;
    }

    rhi::BindGroupLayout MaterialStore::groupLayout(const MaterialDescription &description)
    {
        return materialLayout(!description.parameters.empty(), description.resources);
    }
} // namespace ngen::renderer
