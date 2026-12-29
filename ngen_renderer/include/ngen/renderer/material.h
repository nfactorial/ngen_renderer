// Spec: material-store. Behaviour changes go through it.
#pragma once

#include <ngen/error.h>
#include <ngen/renderer/configuration.h>
#include <ngen/renderer/material_bindings.h>
#include <ngen/renderer/material_layout.h>
#include <ngen/rhi/descriptions.h>
#include <ngen/rhi/device.h>
#include <ngen/rhi/handle.h>

#include <cstddef>
#include <expected>
#include <memory>
#include <optional>
#include <span>
#include <vector>

namespace ngen::renderer
{
    using MaterialHandle = rhi::Handle<struct MaterialTag>;

    // What one resource field of the material's block holds: one element for a field that is not an array. A
    // BufferHandle or BufferRange is a StorageBuffer, and every other resource is the kind of its name.
    struct MaterialResource
    {
        std::vector<rhi::BoundResource> elements;
        // The field's dimension, for textures.
        rhi::TextureDimension dimension = rhi::TextureDimension::Texture2D;
    };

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

    // Which of the two vertex layouts a mesh's vertices have. Both are one interleaved binding 0 of position, normal,
    // tangent and uv0, of stride 48; two UV sets add uv1 after them, for a stride of 56.
    enum class VertexLayout
    {
        OneUvSet,
        TwoUvSets,
    };

    // How a surface renders: the one entry point for configuring it, so later settings are added as fields whose
    // defaults keep existing materials as they are.
    //
    // The description and its spirv agree, as the caller's contract the store cannot check: `parameters` are byte
    // for byte the material's parameter block; the material's ParameterBlock has values exactly when `parameters`
    // is not empty; `resources` has one entry for each of the block's resource fields, in declaration order, with the
    // field's kind, array size and dimension; a texel buffer's format gives the type the field reads; and it declares
    // no other bound resource. ngen_compile_material checks that the material's resources are in set 2; the store
    // cannot check the rest.
    //
    // How many resources of each kind a material may have is the RHI's limit across a pipeline, less what the Frame
    // and Pass groups hold, and is checked by the device.
    struct MaterialDescription
    {
        // ngen_compile_material's output, copied by create.
        std::span<const std::byte> spirv;
        // What the spirv was built from and with: kBuild of the material's layout header, or empty when that is not
        // known. create does not check it and drawing does not use it; builtMaterials gives it back. What it views
        // outlives the last material sharing the shader, instances included, as the header's constants do.
        MaterialBuild build;
        // The bytes of the material's parameter block.
        std::vector<std::byte> parameters;
        // The block's resource fields, in declaration order.
        std::vector<MaterialResource> resources;
        MaterialDomain domain = MaterialDomain::Surface;
        MaterialBlend blend = MaterialBlend::Opaque;
        // Masked's cutoff, finite and from 0 to 1.
        float cutoff = 0.5f;
        // Smooths a Masked material's edges where it is drawn with several samples per pixel. Set only with Masked.
        bool alphaToCoverage = false;
        // CullMode::None makes a two-sided material, whose back faces are lit with their normals reversed.
        rhi::CullMode cull = rhi::CullMode::Back;
        rhi::FrontFace frontFace = rhi::FrontFace::CounterClockwise;
        // The material is drawn in stages with depth, in every one of its stage lists. Without it depthTest and
        // depthWrite have no effect.
        bool depth = true;
        // In a stage with depth, hides the material behind nearer surfaces.
        bool depthTest = true;
        // In a stage with depth, makes the material hide what is drawn later behind it. Unset, Opaque and Masked write
        // and the others do not.
        std::optional<bool> depthWrite;
        // The layout of the meshes it is drawn on, whether or not it reads the second UV set.
        VertexLayout vertexLayout = VertexLayout::OneUvSet;
        // The stage lists it is drawn in, the main one unless given, as the renderer's configuration numbers them.
        std::vector<StageListId> stageLists = {StageListId{}};
    };

    // An instance's own values and resources, given in full, as MaterialDescription's are.
    struct MaterialInstanceDescription
    {
        std::vector<std::byte> parameters;
        std::vector<MaterialResource> resources;
    };

    // What a draw with the material in one stage list binds. `group` is null for a material with no parameters and no
    // resources. `vertexLayout` is the material's, an instance's being its base's.
    struct MaterialBinding
    {
        rhi::PipelineHandle pipeline;
        rhi::BindGroupHandle group;
        VertexLayout vertexLayout = VertexLayout::OneUvSet;
    };

    // A shader made from a known build, and the live material that stands for it.
    struct BuiltMaterial
    {
        MaterialHandle material;
        MaterialBuild build;
    };

    // Owns the materials made on a device: for each, its shader, pipelines, place in the parameter storage and bind
    // group, named by a handle. An instance shares another material's shader and pipelines, which live until the last
    // material sharing them is destroyed, or until replaceShader replaces them. A material's parameters keep the same
    // place, and its bind group is written once, for the material's life. Destroying the store destroys every material
    // still live.
    class MaterialStore
    {
    public:
        // `device` is not owned and must outlive the store. `frameLayout` and `passLayout` are the layouts of the
        // groups bound at BindingSlot::Frame and BindingSlot::Pass with its materials: {0: UniformBuffer,
        // 1: UniformBuffer} over the forward shader's frame block and the light pool, and {0: UniformBuffer} over its
        // camera block. `targets` is what each stage list draws to, by its index.
        MaterialStore(rhi::Device &device, rhi::BindGroupLayout frameLayout, rhi::BindGroupLayout passLayout,
                      std::vector<rhi::PipelineTarget> targets = {rhi::SwapChainTarget{}});

        // A moved-from store holds no device and no materials: its size() is 0, its find() null, its contains() false
        // and its builtMaterials() empty, and otherwise it may only be destroyed or assigned to.
        ~MaterialStore();
        MaterialStore(const MaterialStore &) = delete;
        MaterialStore &operator=(const MaterialStore &) = delete;
        MaterialStore(MaterialStore &&other) noexcept;
        MaterialStore &operator=(MaterialStore &&other) noexcept;

        // Checks the description, then creates the shader and a pipeline for the targets of its stage lists (two when a
        // Masked material with alphaToCoverage has targets of one sample and of several), stores the parameters (when
        // there are any) and creates the bind group (when the material's layout is not empty). InvalidArgument naming
        // the field for a bad description, creating nothing; a step that fails returns the device's error and leaves
        // nothing of the material live, a page of the parameter storage aside.
        [[nodiscard]] std::expected<MaterialHandle, ngen::Error> create(const MaterialDescription &description);

        // Makes a material that shares `base`'s shader and pipelines, with its own parameter values and resources:
        // blend, culling, depth, vertex layout, stage lists and the rest are its base's. `base` may itself be an
        // instance, and the handle is used as one from create is. InvalidArgument naming `base` when it is not live,
        // `parameters` when their size differs from base's, or `resources` when an entry would fail create's checks or
        // they give another group layout than base's, creating nothing; a step that fails returns the device's error,
        // as create does, and leaves `base` as it was.
        [[nodiscard]] std::expected<MaterialHandle, ngen::Error> createInstance(
            MaterialHandle base, const MaterialInstanceDescription &description);

        // Destroys the material's bind group and, when no other live material shares them, its pipelines and then its
        // shader, which the device frees once the frames using them have finished; and releases its place in the
        // parameter storage. A null or stale handle is ignored.
        void destroy(MaterialHandle material);

        // What a draw of the material in that stage list binds. Null for a null or stale handle, and for a list the
        // material doesn't name. Valid until the material is destroyed, another is made or its shader is replaced.
        [[nodiscard]] const MaterialBinding *find(MaterialHandle material, StageListId stageList = {}) const;

        // Whether the handle names a live material, whatever stage lists it names; false for a null or stale handle.
        [[nodiscard]] bool contains(MaterialHandle material) const;

        // Gives the material, and every material that shares its shader, pipelines made from `spirv`. Every handle,
        // parameter value, resource and bind group stays as it is. Called between frames; a binding find gave before
        // it is not used after it. `spirv` declares the same parameter block and resources as the SPIR-V it replaces,
        // as the caller's contract the store cannot check. InvalidArgument naming `material` when it is not live, or
        // `spirv` when it is empty or its size is not a multiple of 4, creating nothing; a step that fails returns the
        // device's error, destroys what it created and leaves every material its shader and pipelines.
        [[nodiscard]] std::expected<void, ngen::Error> replaceShader(MaterialHandle material,
                                                                     std::span<const std::byte> spirv);

        // The number of live materials.
        [[nodiscard]] size_t size() const;

        // For each shader whose material was created with a build, in the order created: that build, and one live
        // material that uses the shader, the base while it lives and then the oldest instance left.
        [[nodiscard]] std::vector<BuiltMaterial> builtMaterials() const;

        // The material's group layout: 0: UniformBuffer when `parameters` is not empty, then for resources[i] a binding
        // at materialResourceBinding(i, hasParameters) of its elements' kind, their number and its dimension,
        // `hasParameters` being `parameters` not empty. The description has passed create's checks.
        [[nodiscard]] static rhi::BindGroupLayout groupLayout(const MaterialDescription &description);

    private:
        // Holds the device, the layouts, what each stage list draws to and the materials.
        struct Impl;

        std::unique_ptr<Impl> impl_;
    };
} // namespace ngen::renderer
