// Spec: material-store. Behaviour changes go through it.
#pragma once

#include <ngen/error.h>
#include <ngen/renderer/material_bindings.h>
#include <ngen/rhi/descriptions.h>
#include <ngen/rhi/device.h>
#include <ngen/rhi/handle.h>

#include <cstddef>
#include <cstdint>
#include <expected>
#include <optional>
#include <span>
#include <vector>

namespace ngen::renderer
{
    using MaterialHandle = rhi::Handle<struct MaterialTag>;

    struct MaterialTexture
    {
        rhi::TextureHandle texture;
        rhi::SamplerHandle sampler;
    };

    // The most textures a material has: the RHI allows 16 SampledTexture and 16 Sampler bindings across a pipeline,
    // and the Frame and Pass groups hold none. Raising it for devices with more is a change to this constant and the
    // RHI's limit.
    constexpr uint32_t kMaxMaterialTextures = 16;

    // What a material describes; a surface is the only domain.
    enum class MaterialDomain
    {
        Surface,
    };

    // How a surface meets what is behind it.
    enum class MaterialBlend
    {
        // Ignores alpha.
        Opaque,
        // Draws only where alpha reaches the cutoff.
        Masked,
        // Transparent: alpha fades the diffuse light and what is behind, not the highlights.
        Premultiplied,
        // Adds the colour to what is behind, its diffuse light faded by alpha.
        Additive,
        // Multiplies what is behind by the colour, ignoring alpha.
        Multiply,
    };

    // How a surface renders: the one entry point for configuring it, so later settings are added as fields whose
    // defaults keep existing materials as they are.
    //
    // The description and its spirv agree, as the caller's contract the store cannot check: `parameters` are byte
    // for byte the material's parameter block; the material's ParameterBlock has values exactly when `parameters`
    // is not empty; its resources are texture and sampler pairs, texture i the 2i-th resource and its sampler the
    // next; and it declares no other bound resource. ngen_compile_material checks that the material's resources are
    // in set 2; the store cannot check the rest.
    struct MaterialDescription
    {
        // ngen_compile_material's output, copied by create.
        std::span<const std::byte> spirv;
        // The bytes of the material's parameter block.
        std::vector<std::byte> parameters;
        std::vector<MaterialTexture> textures;
        MaterialDomain domain = MaterialDomain::Surface;
        MaterialBlend blend = MaterialBlend::Opaque;
        // Masked's cutoff, finite and from 0 to 1.
        float cutoff = 0.5f;
        // Smooths a Masked material's edges on a device with several samples per pixel. Set only with Masked.
        bool alphaToCoverage = false;
        // CullMode::None makes a two-sided material, whose back faces are lit with their normals reversed.
        rhi::CullMode cull = rhi::CullMode::Back;
        rhi::FrontFace frontFace = rhi::FrontFace::CounterClockwise;
        // The material is drawn in a stage with depth. Without it depthTest and depthWrite have no effect.
        bool depth = true;
        // In a stage with depth, hides the material behind nearer surfaces.
        bool depthTest = true;
        // In a stage with depth, makes the material hide what is drawn later behind it. Unset, Opaque and Masked write
        // and the others do not.
        std::optional<bool> depthWrite;
    };

    // What a draw with the material binds. `group` is null for a material with no parameters and no textures.
    struct MaterialBinding
    {
        rhi::PipelineHandle pipeline;
        rhi::BindGroupHandle group;
    };

    // Owns the materials made on a device: for each, its shader, pipeline, parameter buffer and bind group, named by
    // a handle. Destroying the store destroys every material still live.
    class MaterialStore
    {
    public:
        // `device` is not owned and must outlive the store. `frameLayout` and `passLayout` are the layouts of the
        // groups bound at BindingSlot::Frame and BindingSlot::Pass with its materials: {0: UniformBuffer,
        // 1: UniformBuffer} over the forward shader's frame block and the light pool, and {0: UniformBuffer} over its
        // camera block.
        MaterialStore(rhi::Device &device, rhi::BindGroupLayout frameLayout, rhi::BindGroupLayout passLayout);

        // Each material's Resources destroys it, so the store needs no destructor of its own. A moved-from store holds
        // no device and no materials: only destroying it or assigning to it is valid (create would dereference a
        // null device).
        MaterialStore(const MaterialStore &) = delete;
        MaterialStore &operator=(const MaterialStore &) = delete;
        MaterialStore(MaterialStore &&other) noexcept;
        MaterialStore &operator=(MaterialStore &&other) noexcept;

        // Checks the description, then creates the shader, the pipeline, the parameter buffer (when there are
        // parameters) and the bind group (when the material's layout is not empty). InvalidArgument naming the field
        // for a bad description, creating nothing; a step that fails returns the device's error and leaves nothing
        // of the material live.
        [[nodiscard]] std::expected<MaterialHandle, ngen::Error> create(const MaterialDescription &description);

        // Destroys the material's bind group, buffer, pipeline and shader; the device frees them once the frames
        // using them have finished. A null or stale handle is ignored.
        void destroy(MaterialHandle material);

        // Null for a null or stale handle.
        [[nodiscard]] const MaterialBinding *find(MaterialHandle material) const;

        // The number of live materials.
        [[nodiscard]] size_t size() const;

        // The material's group layout: 0: UniformBuffer when `parameters` is not empty, then for texture i
        // materialTextureBinding(i, hasParameters): SampledTexture and materialSamplerBinding(i, hasParameters):
        // Sampler, in that order, `hasParameters` being `parameters` not empty.
        [[nodiscard]] static rhi::BindGroupLayout groupLayout(const MaterialDescription &description);

    private:
        // One material's resources on the device, destroyed with it. Null handles are ignored by the device, so a
        // material still being created destroys only what it has.
        class Resources
        {
        public:
            explicit Resources(rhi::Device &device);
            ~Resources();
            Resources(const Resources &) = delete;
            Resources &operator=(const Resources &) = delete;
            Resources(Resources &&other) noexcept;
            Resources &operator=(Resources &&other) noexcept;

            rhi::ShaderHandle shader;
            rhi::BufferHandle parameters;
            MaterialBinding binding;

        private:
            // Destroys the group, buffer, pipeline and shader, leaving the object empty.
            void release();

            rhi::Device *device_;
        };

        rhi::Device *device_;
        rhi::BindGroupLayout frameLayout_;
        rhi::BindGroupLayout passLayout_;
        rhi::HandlePool<MaterialTag, Resources> materials_;
    };
} // namespace ngen::renderer
