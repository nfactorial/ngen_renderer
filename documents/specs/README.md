# ngen

> - **Template:** v1
> - **Area:** the ngen rendering package: platform layer, RHI, Vulkan backend and renderer
> - **Design:** [renderer](../design/renderer.md) · **Technical:** [renderer](../technical/renderer.md)

ngen is rendering infrastructure for smaller games, layered as platform, RHI (with its Vulkan
backend) and renderer.

## Specs

- [Platform](platform/platform.md): the window interface (native handles, pixel size, resize and suspend events), its SDL3 implementation, and `ngen::Error`.
- [RHI](graphics/rhi/README.md): the backend-neutral device and command list, with its handles, descriptions, barrier model and binding rules.
- [RHI command state](graphics/rhi_command_state.md): the frame state and command rules every command list shares.
- [RHI fake device](graphics/rhi_fake.md): the recording `Device` for tests without a GPU.
- [RHI Vulkan backend](graphics/rhi_vulkan/README.md): the Vulkan implementation of the RHI, with its context, swap chain and rendering.
- [Renderer](graphics/renderer/README.md): the renderer games draw through, with its stages, render list and render graph.
- [Example application](examples/example.md): the triangle, textured sprites and a lit, turning cube drawn through ngen, the visual checks.

## Not yet planned

### Milestone: Material builds

Check: a material importing a helper module of its own, which imports another, is rebuilt when the inner helper changes, and a misspelt `MODEL` stops configure with a message naming it.

- Shared Slang module build (change to `material`): one CMake helper compiles Slang modules and links them, used by `ngen_compile_material` and the lighting build test, and ngen's own modules are compiled once and shared by every material.
- Material build test sources (change to `material`): `material_build.cmake` copies ngen's whole `shaders/` folder, not a hand-kept list of module folders.
- Material model path check (change to `material`): `ngen_compile_material` stops configure with a clear message when a `MODEL` given by path does not exist, so a misspelt built-in name such as `Unlit` is not reported as a missing file at build time (Materials item F2).
- Material helper modules (change to `material`): a material or game model may import helper modules of its own, found through `slangc -depfile` and CMake `DEPFILE` with `-I` ahead of the module arguments and linked in argument order, and the material is rebuilt when any module it imports, directly or indirectly, changes (Materials item F3).
- One import per image (change to `render-graph`): `compile` rejects a second import of the same `BarrierTarget`, so one image never has two independent state tracks that clear, barrier and store it apart (Depth attachments item F2).

### Milestone: Material shape

Check: the example renders as before with its materials in the new shape, a material declaring a resource outside set 2 fails the build naming it, and a C++ parameter struct that disagrees with its material's layout fails the build test.

- Shading model surface (change to `material`): each shading model declares its surface as an associated type, a small integer ID (Unlit 0, Standard 1), and whether it can be deferred or is forward-only.
- Material parameter block (change to `material`): a material declares its parameters, values and resources alike, as one `ParameterBlock` at set 2, and the build fails, from the material's reflection, when any material resource is outside set 2.
- Material layout check (change to `material`): a build test checks a material's C++ parameter struct offsets and each resource's binding against its reflection; a generator of the struct from reflection is offered if easily possible.
- Per-mesh data accessor (change to `material`): shaders reach the 112-byte per-mesh push constants through one accessor, so their storage can move.

### Milestone: Material pipelines

Check: the example draws masked (with and without alpha-to-coverage), premultiplied transparent, additive, multiply and two-sided materials, and a second run starts from the pipeline cache the first saved.

- Blend modes (change to `rhi-descriptions` and `rhi-vulkan`): premultiplied, additive and multiply blending, and an alpha-to-coverage switch.
- Material description state (change to `material`): domain (surface only), masked blend with a cutoff defaulting to 0.5, depth test and write apart, shadow cast and receive, passes and vertex permutations; every pipeline is made when the material is created, and one made at draw time is reported as a diagnostic.
- Depth pass shader (change to `material` and `renderer`): ngen's depth pass shader linked with each material, and one engine depth pipeline shared by opaque materials that need no depth shader of their own.
- Pipeline cache (change to `rhi` and `rhi-vulkan`): the device's pipeline cache is saved and loaded between runs.

### Milestone: Material instances and parameter storage

Check: the example draws many instances of one material, each with its own parameter values and textures.

- Material instances (change to `material`): a material with its own parameter values and textures, sharing its base material's shaders and pipelines.
- Parameter storage (change to `rhi`, `rhi-vulkan` and `material`): each material's uniform block is carved at a fixed offset from a few large buffers, aligned to `minUniformBufferOffsetAlignment`, its set written once at creation.
- Material binding kinds (change to `rhi`, `rhi-vulkan` and `material`): a material's block may hold storage buffers, storage images, texel buffers, textures of any dimension and fixed-size arrays of these, and the C++ side can write each; unbounded arrays only where descriptor indexing exists.
- Material resources owner (change to `material`): `MaterialStore`'s per-material resources hold their shader, parameter buffer, pipeline and group through the renderer's `DeviceResources`, in place of their hand-written `release` and moves.

### Milestone: Standard to glTF

Check: the example's lit cube shows an emissive strength, a non-default index of refraction and specular colour, and a texture on its second UV set.

- Standard dielectric reflectance (change to `material`): F0 from an index of refraction and a specular weight and colour, defaulting to glTF's 4%, and an emissive strength.
- Second UV set (change to `material` and `renderer`): the vertex layout and `MaterialInput` carry two UV sets.
- 16-bit-safe Standard (change to `material`): the BRDF clamps roughness at 0.089 and saturates values before 65504, compiled at 32-bit.

### Milestone: Photometric lighting

Check: the example's lit cube, lit in physical units through a camera exposure and tone mapping, looks correctly exposed.

- Photometric lights and exposure (change to `lighting` and `renderer`): light values in lux, lumens or candela and nits, with a physical camera exposure (EV100) and tone mapping into an HDR target.

### Milestone: Material hot reload

Check: on a desktop development build, editing a material's source while the example runs changes what it draws, and an edit that fails or changes the parameter layout logs an error while the old look stays.

- Material hot reload (change to `material`): the renderer recompiles a material from source in process on desktop development builds, one global Slang session and a new session per reload; a reload that fails or changes the layout is rejected and the old pipelines stay, and a successful one replaces them behind the same handle, freeing the old once no frame in flight uses them.

### Later

- Shared example CMake (change to `example`): `example_add_shader` and `example_configure` move from `example/CMakeLists.txt` into a shared CMake module once a third example uses them.
- Deferred lighting (change to `ngen_renderer`): the deferred path behind the same material model.
- On-tile deferred for mobile (change to `ngen_renderer`): keep the G-buffer in tile memory on tile-based GPUs.
- Vulkan 1.3 path (change to `rhi-vulkan`): dynamic rendering and synchronization2 where the device has them.
- iOS build (change to `platform` and `example`): the example on iOS through MoltenVK.
- Bindless (change to `rhi` and `rhi-vulkan`): an optional bindless binding path where descriptor indexing is available.
- Parallel recording (change to `rhi` and `ngen_renderer`): record command lists on several threads.
- `ngen_scene` (new spec): scene management built on the renderer.
- `ngen_assets` (new spec): asset management.
- `HandlePool` clear or iteration (change to `rhi-handles`): let a pool be cleared or iterated, so a backend can free its live resources without resetting the pool.
- Barrier code in its own files (change to `rhi-barriers`): move the barrier model out of `descriptions.h` and `descriptions.cpp` into `barrier.h` and `barrier.cpp`, so each file belongs to one spec.
- Barrier target traits (change to `rhi-barriers`): one description per `BarrierTarget` alternative (shader-readable, has a device image) in place of the per-alternative visits in the RHI, its backends and the render graph, once a third target exists.
- Performant sprite path (change to `renderer`): persistent per-frame-slot instance buffers, cached bind groups and batching across non-neighbouring sprites, in place of the simple sprite path's per-frame allocations.
- Clustered forward (change to `lighting`): lights binned into screen clusters on the CPU and uploaded in uniform buffers, reading the same light pool, for scenes past 8 lights per mesh.
- Vertex attribute offset bound (change to `rhi-descriptions`): `validate(GraphicsPipelineDescription)` bounds `VertexAttribute::offset` to what every Vulkan device allows (`maxVertexInputAttributeOffset`, at least 2047); decided keep by the answerer for One RHI contract item 3.F1.
- Light assignment (new spec, or part of `ngen_scene`): chooses each mesh's light set from the scene's lights.
- Shadow pass shader (change to `material` and `renderer`): ngen's shadow pass shader linked with each material that casts shadows, once a shadow pass exists.
- Global feature constants (change to `material`): a small fixed set of global features (fog, say) as specialization constants over the same SPIR-V, once the first such feature exists.
- Per-mesh data on Android (change to `material`): where per-mesh data lives, push constants or uniform blocks, decided by measurement on Mali and Adreno devices.
- Material standards importer (part of `ngen_assets`): other material standards mapped onto Standard, accepting what doesn't fit.
- Fade blend mode (change to `material` and `rhi-descriptions`): alpha attenuates specular as well as diffuse.
- Transparent depth and shadows (change to `material` and `renderer`): a depth strategy for transparent self-overlap, and transparent shadows.
- Per-object parameters (change to `material`): a small block of values a draw can override without a new material.
- Vertex deformation (change to `material`): materials that move vertices, with their code in the depth and shadow passes, previous-frame positions and wider bounds.
- More material domains (change to `material`): decal and post-process materials, each its own contract.
