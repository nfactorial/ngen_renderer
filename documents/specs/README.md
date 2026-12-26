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
- [Example application](examples/example.md): the triangle, textured sprites, a lit, turning cube, a scene of every kind of material and a grid of material instances drawn through ngen, the visual checks.

## Not yet planned

### Milestone: Material instances and parameter storage

Check: the example draws many instances of one material, each with its own parameter values and textures.

- Shared bind group entry check (change to `rhi-descriptions`, called by `rhi-fake` and `rhi-vulkan`): one check for each entry of a bind group, given its layout binding and the description of the resource it names, runs the liveness, buffer range and texture dimension rules that `FakeDevice::createBindGroup` and `DeviceImpl::createBindGroup` each sequence themselves, so a new rule is wired in once; planned into this milestone by the user, item 3.F1.
- One loader for the Vulkan test shaders (change to `rhi-vulkan`; tests only): the seven loaders in `ngen_rhi_vulkan/tests/test_support.h`, each with its own path macro, become one that takes a shader's name and reads it from `NGEN_TEST_SHADER_DIRECTORY`, as the texture dimension tests do; planned into this milestone by the user, item 3.F2.
- Split the material reflection check (change to `material-build`): the block check and the C++ header writer in `cmake/material_reflection_check.cmake` move to included files of their own, which the link rule's `DEPENDS` in `cmake/materials.cmake` and the script copy in `ngen_renderer/tests/material_build.cmake` both name; nothing it accepts, refuses or writes changes; planned into this milestone by the user, item 4.F1.
- Split the material store's tests (change to `material-store`; tests only): the `MaterialStoreTest` fixture and its helpers in `ngen_renderer/tests/material_tests.cpp` move to a test header, and its creation, pipeline state, lifetime and instance tests to a file for each area, every test kept; planned into this milestone by the user, item 7.F1.
- Parameter bytes helper (change to `example`): one function in the example support code turns a material's parameter struct into bytes, in place of the hand-written copies in the mesh, materials and instances examples; planned into this milestone by the user, item 9.F1.

### Milestone: Standard to glTF

Check: the example's lit cube shows an emissive strength, a non-default index of refraction and specular colour, and a texture on its second UV set.

- Standard shading values test (change to `material`): a test evaluates the Standard model and checks the colours its acceptance criteria state, which no test does; before the changes below, so they are checked against it.
- Standard dielectric reflectance (change to `material`): F0 from an index of refraction and a specular weight and colour, defaulting to glTF's 4%, and an emissive strength.
- Second UV set (change to `material` and `renderer`): the vertex layout and `MaterialInput` carry two UV sets.
- 16-bit-safe Standard (change to `material`): the BRDF clamps roughness at 0.089 and saturates values before 65504, compiled at 32-bit.

### Milestone: Render to texture

Check: the example draws its lit cube into a texture and shows that texture on a sprite in the window.

- Vulkan image owner (change to `rhi-vulkan` and `rhi-vulkan-swap-chain`; before render targets): one move-only internal class owns an image, its VMA allocation and its view, used by `Texture` and by the swap chain's depth and multisampled images in place of their near-identical creation and hand-written release; nothing public changes.
- Device resources class (change to `rhi-vulkan`; before render targets): `DeviceImpl`'s resource pools, with their create, write, find and destroy code, its set-layout cache, descriptor pools and uploader move to a class and file of their own; the frame number, the GPU wait before a texture write and device-loss recording stay in `DeviceImpl`, and nothing public changes.
- Barrier target traits (change to `rhi-barriers` and `render-graph`; before render targets, which add a third target): one description per `BarrierTarget` alternative (shader-readable, has a device image) in place of the per-alternative visits in the RHI, its backends and the render graph; `validatePass`'s two messages that assume the swap chain's image or depth image name the target that failed.
- Render targets (change to `rhi`, `rhi-descriptions`, `rhi-vulkan` and `render-graph`): colour and depth images a pass draws to and a later pass samples, each with its own size and sample count, apart from the swap chain's; pipelines get a variant for each target's format and sample count, made when the pipeline is created.
- Render-to-texture stage lists (change to `renderer`; needs render targets): the configuration holds named stage lists beside the main one, each fixed at creation with its target's format, sample count and depth use; each frame the game submits render-to-texture actions, each a stage list, a target and a render list, drawn in the order submitted and before the main list, all in one render graph, with no pre-rotation when drawing to a texture. Open questions: whether each action has its own light pool or the frame shares one, since lights belong to the render list and a second view of the same scene would upload them twice; and how a material says which stage lists it is used with, so its pipeline variants are made when it is created.

### Milestone: Photometric lighting

Check: the example's lit cube, lit in physical units through a camera exposure and tone mapping, looks correctly exposed.

- Photometric lights and exposure (change to `lighting` and `renderer`; needs render targets): light values in lux, lumens or candela and nits, with a physical camera exposure (EV100) and tone mapping into an HDR target.

### Milestone: Material hot reload

Check: on a desktop development build, editing a material's source while the example runs changes what it draws, and an edit that fails or changes the parameter layout logs an error while the old look stays.

- Material hot reload (change to `material`): the renderer recompiles a material from source in process on desktop development builds, one global Slang session and a new session per reload; a reload that fails or changes the layout is rejected and the old pipelines stay, and a successful one replaces them behind the same handle, freeing the old once no frame in flight uses them.

### Milestone: Upscaled rendering

Check: the example draws its scene at half the window's resolution, with and without multisampling, and upscales it to fill the window, while the sprites over it stay as sharp as at full resolution.

- Upscaled rendering (change to `renderer`; needs render targets): the scene's stages draw at a render resolution below the window's, set by the game (1080p on a 4K display, say), and are upscaled into the swap chain image; the UI stage draws after that at full resolution, and multisampling applies to the smaller scene image, so neither costs what the display's size would.
- Upscaled example (change to `example`): a mesh scene with sprites over it that takes its render resolution and sample count as arguments, so full and reduced resolution can be compared.

### Later

- Shared example CMake (change to `example`): `example_add_shader` and `example_configure` move from `example/CMakeLists.txt` into a shared CMake module once a third example uses them.
- Deferred lighting (change to `ngen_renderer`): the deferred path behind the same material model.
- On-tile deferred for mobile (change to `ngen_renderer`): keep the G-buffer in tile memory on tile-based GPUs.
- Vulkan 1.3 path (change to `rhi-vulkan`): dynamic rendering and synchronization2 where the device has them.
- iOS build (change to `platform` and `example`): the example on iOS through MoltenVK.
- Bindless (change to `rhi`, `rhi-vulkan`, `material-build` and `material-store`): an optional bindless binding path where descriptor indexing is available, bringing unbounded arrays in a material's block.
- Shader writes from materials (change to `rhi`, `rhi-vulkan`, `render-graph`, `material-build` and `material-store`): a material's block may hold storage images and read-write buffers, with the barriers their writes need and a way for a pass to declare them.
- Parallel recording (change to `rhi` and `ngen_renderer`): record command lists on several threads.
- `ngen_scene` (new spec): scene management built on the renderer.
- `ngen_assets` (new spec): asset management.
- `HandlePool` clear or iteration (change to `rhi-handles`): let a pool be cleared or iterated, so a backend can free its live resources without resetting the pool.
- Barrier code in its own files (change to `rhi-barriers`): move the barrier model out of `descriptions.h` and `descriptions.cpp` into `barrier.h` and `barrier.cpp`, so each file belongs to one spec.
- Performant sprite path (change to `renderer`): persistent per-frame-slot instance buffers, cached bind groups and batching across non-neighbouring sprites, in place of the simple sprite path's per-frame allocations.
- Clustered forward (change to `lighting`): lights binned into screen clusters on the CPU and uploaded in uniform buffers, reading the same light pool, for scenes past 8 lights per mesh.
- Vertex attribute offset bound (change to `rhi-descriptions`): `validate(GraphicsPipelineDescription)` bounds `VertexAttribute::offset` to what every Vulkan device allows (`maxVertexInputAttributeOffset`, at least 2047); decided keep by the answerer for One RHI contract item 3.F1.
- Block-less materials (change to `material-build`): the reflection check accepts a material with no `ParameterBlock` (`cmake/material_reflection_check.cmake`), though `material` says a material declares its parameters in one; reject it, or say it is allowed; from the Material layout check second opinion.
- Light assignment (new spec, or part of `ngen_scene`): chooses each mesh's light set from the scene's lights.
- Depth pass shader (change to `material` and `renderer`): ngen's depth pass shader linked with each material, cutting masked pixels as the forward shader does, and one engine depth pipeline shared by opaque materials that need no depth shader of their own; built with the first pass that draws depth alone, a shadow pass or a depth pre-pass.
- Shadow pass shader (change to `material` and `renderer`): ngen's shadow pass shader linked with each material that casts shadows, once a shadow pass exists.
- Material shadow settings (change to `material-store`): whether a material casts and receives shadows, added to `MaterialDescription` with the shadow pass, the first code to read them.
- Material passes (change to `material-store`): the passes a material takes part in, added to `MaterialDescription` with the first pass beside the forward one; `create` then makes one pipeline for each pass.
- Vertex permutations (change to `material-store` and `material`): the vertex kinds a material is used with (static, skinned, morphed), added to `MaterialDescription` with the first kind beside static; `create` then makes one pipeline for each.
- Shader rebuild on import change (change to `renderer` and `example`): `ngen_compile_slang` (`cmake/shaders.cmake`) has no depfile, so a shader isn't rebuilt when a file it imports or includes changes; give it `-depfile`/`DEPFILE` as `ngen_compile_slang_module` has; decided keep by the answerer for Shared Slang module build item 2.F1.
- Spec line in the older Vulkan test shaders (change to `rhi-vulkan`): `test_constants`, `test_coverage`, `test_textured` and `test_triangle` in `ngen_rhi_vulkan/tests/shaders/` start with the `// Spec:` line every source file has; decided keep by the answerer for Read-only buffers and fixed-size arrays item 2.F1.
- Global feature constants (change to `material`): a small fixed set of global features (fog, say) as specialization constants over the same SPIR-V, once the first such feature exists.
- Per-mesh data on Android (change to `material`): where per-mesh data lives, push constants or uniform blocks, decided by measurement on Mali and Adreno devices.
- Material struct generator (change to `material`): a build step that generates a material's C++ parameter struct from its reflection, beside the layout check.
- Material standards importer (part of `ngen_assets`): other material standards mapped onto Standard, accepting what doesn't fit.
- Fade blend mode (change to `material` and `rhi-descriptions`): alpha attenuates specular as well as diffuse.
- Transparent depth and shadows (change to `material` and `renderer`): a depth strategy for transparent self-overlap, and transparent shadows.
- Per-object parameters (change to `material`): a small block of values a draw can override without a new material.
- Vertex deformation (change to `material`): materials that move vertices, with their code in the depth and shadow passes, previous-frame positions and wider bounds.
- More material domains (change to `material`): decal and post-process materials, each its own contract.
