// Spec: material-store. Behaviour changes go through it.
#include <ngen/renderer/material.h>

#include <string>
#include <utility>

namespace ngen::renderer
{
    namespace
    {
        // The largest parameter block: the uniform buffer range every Vulkan device supports.
        constexpr size_t kMaxParameterBytes = 16384;

        // The forward shader's push constants: the 64-byte world matrix then the 48-byte packed light set.
        constexpr uint32_t kPushConstantSize = 112;

        // The forward shader's vertex layout: one interleaved binding 0 of position, normal, tangent (with the
        // bitangent's sign in w) and uv.
        constexpr uint32_t kVertexStride = 48;

        std::unexpected<ngen::Error> invalid(std::string message)
        {
            return std::unexpected(ngen::makeError(ngen::ErrorCode::InvalidArgument, std::move(message)));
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
            if (description.textures.size() > kMaxMaterialTextures)
            {
                return invalid("create: textures holds " + std::to_string(description.textures.size()) +
                               " entries, above kMaxMaterialTextures (" + std::to_string(kMaxMaterialTextures) +
                               ")");
            }
            return {};
        }

        rhi::GraphicsPipelineDescription pipelineDescription(const rhi::ShaderHandle shader,
                                                             const MaterialDescription &description,
                                                             const rhi::BindGroupLayout &frameLayout,
                                                             const rhi::BindGroupLayout &passLayout,
                                                             const rhi::BindGroupLayout &materialLayout)
        {
            rhi::GraphicsPipelineDescription pipeline;
            pipeline.vertex = {shader, "vertexMain"};
            pipeline.fragment = {shader, "fragmentMain"};
            pipeline.bindings = {{0, kVertexStride}};
            pipeline.attributes = {
                {0, 0, rhi::Format::R32G32B32Float, 0},     // position
                {1, 0, rhi::Format::R32G32B32Float, 12},    // normal
                {2, 0, rhi::Format::R32G32B32A32Float, 24}, // tangent
                {3, 0, rhi::Format::R32G32Float, 40},       // uv
            };
            pipeline.topology = rhi::Topology::TriangleList;
            pipeline.cull = description.cull;
            pipeline.frontFace = description.frontFace;
            pipeline.blend = description.blend;
            pipeline.groups[static_cast<size_t>(rhi::BindingSlot::Frame)] = frameLayout;
            pipeline.groups[static_cast<size_t>(rhi::BindingSlot::Pass)] = passLayout;
            pipeline.groups[static_cast<size_t>(rhi::BindingSlot::Material)] = materialLayout;
            pipeline.pushConstantSize = kPushConstantSize;
            if (description.depth)
            {
                pipeline.depth = {true, true, rhi::CompareOp::Greater};
            }
            return pipeline;
        }
    } // namespace

    MaterialStore::Resources::Resources(rhi::Device &device) : device_(&device)
    {
    }

    MaterialStore::Resources::~Resources()
    {
        release();
    }

    MaterialStore::Resources::Resources(Resources &&other) noexcept
        : shader(std::exchange(other.shader, {})),
          parameters(std::exchange(other.parameters, {})),
          binding(std::exchange(other.binding, {})),
          device_(std::exchange(other.device_, nullptr))
    {
    }

    MaterialStore::Resources &MaterialStore::Resources::operator=(Resources &&other) noexcept
    {
        if (this != &other)
        {
            release();
            shader = std::exchange(other.shader, {});
            parameters = std::exchange(other.parameters, {});
            binding = std::exchange(other.binding, {});
            device_ = std::exchange(other.device_, nullptr);
        }
        return *this;
    }

    void MaterialStore::Resources::release()
    {
        if (device_ != nullptr)
        {
            device_->destroy(binding.group);
            device_->destroy(parameters);
            device_->destroy(binding.pipeline);
            device_->destroy(shader);
            device_ = nullptr;
        }
    }

    MaterialStore::MaterialStore(rhi::Device &device, rhi::BindGroupLayout frameLayout,
                                 rhi::BindGroupLayout passLayout)
        : device_(&device), frameLayout_(std::move(frameLayout)), passLayout_(std::move(passLayout))
    {
    }

    MaterialStore::MaterialStore(MaterialStore &&other) noexcept
        : device_(std::exchange(other.device_, nullptr)),
          frameLayout_(std::exchange(other.frameLayout_, {})),
          passLayout_(std::exchange(other.passLayout_, {})),
          materials_(std::exchange(other.materials_, {}))
    {
    }

    MaterialStore &MaterialStore::operator=(MaterialStore &&other) noexcept
    {
        if (this != &other)
        {
            device_ = std::exchange(other.device_, nullptr);
            frameLayout_ = std::exchange(other.frameLayout_, {});
            passLayout_ = std::exchange(other.passLayout_, {});
            materials_ = std::exchange(other.materials_, {});
        }
        return *this;
    }

    std::expected<MaterialHandle, ngen::Error> MaterialStore::create(const MaterialDescription &description)
    {
        if (auto valid = validate(description); !valid)
        {
            return std::unexpected(std::move(valid.error()));
        }

        // From here the material owns what it creates, so an early return destroys it.
        Resources material(*device_);

        auto shader = device_->createShader(rhi::ShaderDescription{description.spirv});
        if (!shader)
        {
            return std::unexpected(std::move(shader.error()));
        }
        material.shader = *shader;

        const rhi::BindGroupLayout layout = groupLayout(description);
        auto pipeline =
            device_->createPipeline(pipelineDescription(*shader, description, frameLayout_, passLayout_, layout));
        if (!pipeline)
        {
            return std::unexpected(std::move(pipeline.error()));
        }
        material.binding.pipeline = *pipeline;

        const bool hasParameters = !description.parameters.empty();
        if (hasParameters)
        {
            auto buffer = device_->createBuffer(
                rhi::BufferDescription{description.parameters.size(), rhi::BufferUsage::Uniform});
            if (!buffer)
            {
                return std::unexpected(std::move(buffer.error()));
            }
            material.parameters = *buffer;
            if (auto written = device_->writeBuffer(*buffer, 0, description.parameters); !written)
            {
                return std::unexpected(std::move(written.error()));
            }
        }

        if (!layout.bindings.empty())
        {
            rhi::BindGroupDescription group;
            group.layout = layout;
            if (!material.parameters.isNull())
            {
                group.entries.push_back({0, material.parameters});
            }
            for (uint32_t i = 0; i < description.textures.size(); ++i)
            {
                group.entries.push_back({materialTextureBinding(i, hasParameters), description.textures[i].texture});
                group.entries.push_back({materialSamplerBinding(i, hasParameters), description.textures[i].sampler});
            }
            auto created = device_->createBindGroup(group);
            if (!created)
            {
                return std::unexpected(std::move(created.error()));
            }
            material.binding.group = *created;
        }

        return materials_.insert(std::move(material));
    }

    void MaterialStore::destroy(const MaterialHandle material)
    {
        // Removing the material from the pool destroys its Resources, and so its resources on the device.
        materials_.remove(material);
    }

    const MaterialBinding *MaterialStore::find(const MaterialHandle material) const
    {
        const Resources *const resources = materials_.get(material);
        return resources != nullptr ? &resources->binding : nullptr;
    }

    size_t MaterialStore::size() const
    {
        return materials_.size();
    }

    rhi::BindGroupLayout MaterialStore::groupLayout(const MaterialDescription &description)
    {
        rhi::BindGroupLayout layout;
        const bool hasParameters = !description.parameters.empty();
        if (hasParameters)
        {
            layout.bindings.push_back({0, rhi::BindingKind::UniformBuffer});
        }
        for (uint32_t i = 0; i < description.textures.size(); ++i)
        {
            layout.bindings.push_back({materialTextureBinding(i, hasParameters), rhi::BindingKind::SampledTexture});
            layout.bindings.push_back({materialSamplerBinding(i, hasParameters), rhi::BindingKind::Sampler});
        }
        return layout;
    }
} // namespace ngen::renderer
