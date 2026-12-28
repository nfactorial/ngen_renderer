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
- [Example application](examples/README.md): the triangle, textured sprites, a lit, turning die with glowing spots, a scene of every kind of material, a grid of material instances and a scene with bloom and tone mapping of its own drawn through ngen, the visual checks.
- [Android example](example_android.md): the Gradle project that packages the triangle example as an APK, with the validation layer in debug builds.

## Not yet planned

### Milestone: Zero-allocation frames

Check: a test draws the instances, mesh and post effects examples and reports that a frame, once warmed up, makes no heap allocation in the scene, the renderer, the RHI or the Vulkan backend, and the three examples look as before.

- Frame allocation test (change to `example`; first, so the count is held while it comes down): a test counts the `operator new` calls of a warmed-up frame of the instances, mesh and post effects scenes on the Vulkan device, in an optimised build because MSVC's debug containers allocate for themselves, and fails above a limit that starts at the count of the day; `Renderer::render` made 83, 243 and 334 in 2026-12, once error names were no longer built for valid items.
- Frame constants (new spec, under the renderer): a provider of per-frame constant memory with a capacity the game states in the renderer's configuration. A request takes the next aligned place; one that does not fit is an error naming the size asked for, what is in use and the capacity, and it never wraps or grows. The game can read the capacity, what the last frame used and the most any frame has used, at any time, to see how it is doing during development and to choose the capacity. The game asks it for push constant bytes while it builds a list, held in CPU memory until `render` returns, and gets an offset and size in place of a pointer. Reasons: `documents/technical/renderer.md`, *Per-frame constants*.
- Uniform data from frame constants (change to `renderer`): each render list's rotation, light pool and cameras are written to a uniform buffer with a region for each frame in flight, reused once that frame has finished, in place of buffers created every frame. Each list has a fixed place in the region, so its bind groups are kept too, with no dynamic offsets in the RHI. A frame that needs more than the capacity fails before it begins.
- Reused frame storage (change to `renderer`, `render-graph` and `lighting`): the renderer keeps the storage of its list requests, per-stage draws, packed light pools and render graph, compiled passes and names included, from frame to frame, and builds an action's name only for an error.
- Performant sprite path (change to `renderer`): persistent per-frame-slot instance buffers, cached bind groups and batching across non-neighbouring sprites, in place of the simple sprite path's per-frame allocations.
- Draw items without vectors (change to `renderer`; can be built before the rest but for the push constants, which need Frame constants): `DrawItem` holds a `std::array` of 4 vertex buffers, whose index is the binding and where a null buffer is unused, and a reference to its push constants in the frame constants; `MeshItem` holds one vertex buffer, because its materials read only binding 0. `RenderList::add` takes both by `const&`.
- Reused action lists (change to `renderer` and `example`): a game keeps its render-to-texture actions' render lists from frame to frame, and the examples' `SceneFrame` does, in place of making them again.

### Milestone: Photometric lighting

Check: the example's lit die, lit in physical units through a camera exposure and tone mapping, looks correctly exposed.

- Photometric lights and exposure (change to `lighting` and `renderer`; needs render targets): light values in lux, lumens or candela and nits, with a physical camera exposure (EV100) and tone mapping into an HDR target. Review this line and the milestone's check with the user before planning it: tone mapping may have a default, but a game must be able to replace it or leave it out, so what the renderer does itself and what it leaves to the game is still to be settled.

### Milestone: Material hot reload

Check: on a desktop development build, editing a material's source while the example runs changes what it draws, and an edit that fails or changes the parameter layout logs an error while the old look stays.

- Material hot reload (change to `material`): the renderer recompiles a material from source in process on desktop development builds, one global Slang session and a new session per reload; a reload that fails or changes the layout is rejected and the old pipelines stay, and a successful one replaces them behind the same handle, freeing the old once no frame in flight uses them.

### Milestone: Upscaled rendering

Check: the example draws its scene at half the window's resolution, with and without multisampling, and upscales it to fill the window, while the sprites over it stay as sharp as at full resolution.

- Upscaled rendering (change to `renderer`; needs render targets): the scene's stages draw at a render resolution below the window's, set by the game (1080p on a 4K display, say), and are upscaled into the swap chain image; the UI stage draws after that at full resolution, and multisampling applies to the smaller scene image, so neither costs what the display's size would.
- Upscaled example (new spec in `examples/`): a mesh scene with sprites over it that takes its render resolution and sample count as arguments, so full and reduced resolution can be compared.

### Later

- Shared example CMake (change to `example`): `example_add_shader` and `example_configure` move from `example/CMakeLists.txt` into a shared CMake module once a third example uses them.
- Example support tests in their own file (change to `example` and `example-materials`): the message sink and pipeline cache file tests move out of `example/tests/materials_tests.cpp`, so each file belongs to one spec.
- Deferred lighting (change to `ngen_renderer`): the deferred path behind the same material model.
- On-tile deferred for mobile (change to `ngen_renderer`): keep the G-buffer in tile memory on tile-based GPUs.
- Vulkan 1.3 path (change to `rhi-vulkan`): dynamic rendering and synchronization2 where the device has them.
- Synchronization validation in tests (change to `rhi-vulkan`): the `gpu` tests turn on the Khronos layer's synchronization validation, so a barrier with the wrong stages or accesses fails them; from the Rendering to textures second opinion.
- iOS build (change to `platform` and `example`): the example on iOS through MoltenVK.
- Bindless (change to `rhi`, `rhi-vulkan`, `material-build` and `material-store`): an optional bindless binding path where descriptor indexing is available, bringing unbounded arrays in a material's block.
- Shader writes from materials (change to `rhi`, `rhi-vulkan`, `render-graph`, `material-build` and `material-store`): a material's block may hold storage images and read-write buffers, with the barriers their writes need and a way for a pass to declare them.
- Parallel recording (change to `rhi` and `ngen_renderer`): record command lists on several threads.
- `ngen_scene` (new spec): scene management built on the renderer.
- `ngen_assets` (new spec): asset management.
- `HandlePool` clear or iteration (change to `rhi-handles`): let a pool be cleared or iterated, so a backend can free its live resources without resetting the pool.
- Barrier code in its own files (change to `rhi-barriers`): move the barrier model out of `descriptions.h` and `descriptions.cpp` into `barrier.h` and `barrier.cpp`, so each file belongs to one spec.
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
- Ambient occlusion (change to `material`): Standard takes an occlusion value, which a material can read from a texture as glTF does, and it darkens ambient light only.
- Fade blend mode (change to `material` and `rhi-descriptions`): alpha attenuates specular as well as diffuse.
- Transparent depth and shadows (change to `material` and `renderer`): a depth strategy for transparent self-overlap, and transparent shadows.
- Per-object parameters (change to `material`): a small block of values a draw can override without a new material.
- Vertex deformation (change to `material`): materials that move vertices, with their code in the depth and shadow passes, previous-frame positions and wider bounds.
- More material domains (change to `material`): decal and post-process materials, each its own contract.
- Parallel-safe probe builds (change to `material-build`): the test probes' target waits for the test materials' target (`ngen_renderer/tests/CMakeLists.txt`), so a `--parallel` Visual Studio build no longer runs one material's link and reflection check twice at once and fails; decided keep by the answerer for Standard to glTF item 1.F1.
- Failing texture and sampler calls in tests (change to `renderer`): `ForwardingDevice` (`ngen_renderer/tests/forwarding_device.h`) can make `createTexture`, `writeTexture` and `createSampler` fail, and the example scenes' tests cover a `create`, and the post effects scene's `draw`, that fails at each; decided keep by the answerer for Standard to glTF item 5.F1.
- Sampled sRGB texture test (change to `rhi-vulkan`): a `gpu` test samples an `R8G8B8A8Srgb` texture and checks the linearised colour, so a wrong format choice for it fails; decided keep by the answerer for Render to texture item 3.F1.
- One `invalid` helper (change to `platform`): the eight identical `invalid(std::string)` helpers in `ngen_rhi`, `ngen_renderer` and `ngen_rhi_vulkan` become one function beside `makeError`; decided keep by the answerer for Render to texture item 4.F1.
