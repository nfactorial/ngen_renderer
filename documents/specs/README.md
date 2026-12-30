# ngen

> - **Template:** v1
> - **Area:** the ngen rendering package: platform layer, RHI, Vulkan backend and renderer
> - **Design:** [renderer](../design/renderer.md) · **Technical:** [renderer](../technical/renderer.md)

ngen is rendering infrastructure for smaller games, layered as platform, RHI (with its Vulkan
backend) and renderer.

## Specs

- [Build](build.md): the root CMake project: the module folders, options, presets and package fetching.
- [Platform](platform/platform.md): the window interface (native handles, pixel size, resize and suspend events), its SDL3 implementation, and `ngen::Error`.
- [RHI](graphics/rhi/README.md): the backend-neutral device and command list, with its handles, descriptions, barrier model and binding rules.
- [RHI command state](graphics/rhi_command_state.md): the frame state and command rules every command list shares.
- [RHI fake device](graphics/rhi_fake.md): the recording `Device` for tests without a GPU.
- [RHI Vulkan backend](graphics/rhi_vulkan/README.md): the Vulkan implementation of the RHI, with its context, swap chain and rendering.
- [Renderer](graphics/renderer/README.md): the renderer games draw through, with its stages, render list and render graph.
- [Material reload](graphics/material_reload.md): the desktop development library that recompiles a running game's materials when their source is saved.
- [Tone mapper](graphics/tone_mapper.md): the optional tone mapping pass a game can add to its frame.
- [Example application](examples/README.md): the triangle, textured sprites, a lit, turning die with glowing spots, a scene of every kind of material, a grid of material instances, a scene with bloom and tone mapping of its own, a die lit in real units and a die drawn below the window's resolution, drawn through ngen, the visual checks.
- [Android example](example_android.md): the Gradle project that packages the triangle example as an APK, with the validation layer in debug builds.

## Not yet planned

### Milestone: One ngen repository

Check: from `audio/`, configure, build and test with the commands in `audio/CLAUDE.md`, and see no Vulkan or SDL in the output; then do the same from `graphics/` and run `example_mesh`. Repeat both on the Mac.

- Shared arguments for child-project tests (change to `material-build` and `material-reload`): the generator and tool arguments that each test building a child project repeats, in `graphics/renderer/tests/CMakeLists.txt` and `graphics/material_reload/tests/CMakeLists.txt`, come from one list set beside `child_project.cmake`.
- Child-project helpers in the parent test (change to `material-build`): `graphics/renderer/tests/material_parent.cmake` configures and builds with `child_project.cmake`'s `configureProject` and `expectBuilt` in place of commands of its own.
- Users of the child-project script (change to `material-build`): the opening comment of `graphics/renderer/tests/child_project.cmake` says it serves any library's test scripts, the material reload ones included.
- Spec line in the build files (change to `build`): the `CMakeLists.txt` of each library, of its tests, of `platform/sdl/` and of `example/` opens with the `# Spec:` line CLAUDE.md asks for.

### Later

- Sprite batching by texture (change to `renderer`): ngen's sprites that aren't neighbours batched by texture and sampler where their order can't be seen to change, for fewer draws.
- Allocation test on macOS (change to `example`): `example_allocation_tests` runs on macOS too, counting only ngen's own allocations, because the driver's go through the same `operator new` there.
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
- Destroying without allocating (change to `rhi-handles`): `HandlePool::remove` and `RetiringPool::retire` (`graphics/rhi/include/ngen/rhi/handle.h`, `retiring_pool.h`) can each grow a vector, so an allocation that fails while a destructor or a `noexcept` move destroys a handle ends the process; the room is made when the value is inserted instead; from the Samplers second opinion.
- Barrier code in its own files (change to `rhi-barriers`): move the barrier model out of `descriptions.h` and `descriptions.cpp` into `barrier.h` and `barrier.cpp`, so each file belongs to one spec.
- Clustered forward (change to `lighting`): lights binned into screen clusters on the CPU and uploaded in uniform buffers, reading the same light pool, for scenes past 8 lights per mesh.
- Vertex attribute offset bound (change to `rhi-descriptions`): `validate(GraphicsPipelineDescription)` bounds `VertexAttribute::offset` to what every Vulkan device allows (`maxVertexInputAttributeOffset`, at least 2047); decided keep by the answerer for One RHI contract item 3.F1.
- Block-less materials (change to `material-build`): the reflection check accepts a material with no `ParameterBlock` (`graphics/renderer/cmake/material_reflection_check.cmake`), though `material` says a material declares its parameters in one; reject it, or say it is allowed; from the Material layout check second opinion.
- Light assignment (new spec, or part of `ngen_scene`): chooses each mesh's light set from the scene's lights.
- Depth pass shader (change to `material` and `renderer`): ngen's depth pass shader linked with each material, cutting masked pixels as the forward shader does, and one engine depth pipeline shared by opaque materials that need no depth shader of their own; built with the first pass that draws depth alone, a shadow pass or a depth pre-pass.
- Shadow pass shader (change to `material` and `renderer`): ngen's shadow pass shader linked with each material that casts shadows, once a shadow pass exists.
- Material shadow settings (change to `material-store`): whether a material casts and receives shadows, added to `MaterialDescription` with the shadow pass, the first code to read them.
- Material passes (change to `material-store`): the passes a material takes part in, added to `MaterialDescription` with the first pass beside the forward one; `create` then makes one pipeline for each pass.
- Vertex permutations (change to `material-store` and `material`): the vertex kinds a material is used with (static, skinned, morphed), added to `MaterialDescription` with the first kind beside static; `create` then makes one pipeline for each.
- Shader rebuild on import change (change to `renderer` and `example`): `ngen_compile_slang` (`graphics/cmake/shaders.cmake`) has no depfile, so a shader isn't rebuilt when a file it imports or includes changes; give it `-depfile`/`DEPFILE` as `ngen_compile_slang_module` has; decided keep by the answerer for Shared Slang module build item 2.F1.
- Spec line in the older Vulkan test shaders (change to `rhi-vulkan`): `test_constants`, `test_coverage`, `test_textured` and `test_triangle` in `graphics/rhi_vulkan/tests/shaders/` start with the `// Spec:` line every source file has; decided keep by the answerer for Read-only buffers and fixed-size arrays item 2.F1.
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
- Parallel-safe probe builds (change to `material-build`): the test probes' target waits for the test materials' target (`graphics/renderer/tests/CMakeLists.txt`), so a `--parallel` Visual Studio build no longer runs one material's link and reflection check twice at once and fails; decided keep by the answerer for Standard to glTF item 1.F1.
- Failing texture and sampler calls in tests (change to `renderer`): `ForwardingDevice` (`graphics/renderer/tests/forwarding_device.h`) can make `createTexture` and `writeTexture` fail, as it can `createSampler`, and the example scenes' tests cover a `create`, and the post effects scene's `draw`, that fails at each; decided keep by the answerer for Standard to glTF item 5.F1.
- Sampled sRGB texture test (change to `rhi-vulkan`): a `gpu` test samples an `R8G8B8A8Srgb` texture and checks the linearised colour, so a wrong format choice for it fails; decided keep by the answerer for Render to texture item 3.F1.
- One `invalid` helper (change to `platform`): the eight identical `invalid(std::string)` helpers in `ngen_rhi`, `ngen_renderer` and `ngen_rhi_vulkan` become one function beside `makeError`; decided keep by the answerer for Render to texture item 4.F1.
- Error text of a drawn texture (change to `rhi-command-state`): `drawnTexture` (`graphics/rhi/source/command_state.cpp`) builds its error's text, the target's name included, only once the error has happened, as CLAUDE.md's *Allocation* rules say; from Reused frame end item 3.F1.
- Sampler liveness check (change to `rhi`, `rhi-vulkan`, `rhi-fake` and `renderer`): `Device` gains `samplerDescription(SamplerHandle)`, as it has `textureDescription`, and the renderer releases a kept sprite group once its sampler is destroyed too, for a game that remakes samplers over a long-lived texture; decided by the answerer for Kept sprite resources item 7.D1.
- Build folders for CLion and the command line (change to `platform`): the Windows configure preset and a CLion preset that uses CLion's own CMake get a build folder each, because both configure `build/windows` and two configures failed while SDL3 was being cloned again; that switching between the two CMakes causes the clone is not confirmed; decided keep by the answerer for Tone mapper item 2.F2.
- Comparable pipeline descriptions (change to `rhi-descriptions`): `VertexAttribute`, `VertexBinding`, `ShaderEntry` and `GraphicsPipelineDescription` (`graphics/rhi/include/ngen/rhi/descriptions.h`) get a defaulted `operator==`, as the descriptions beside them have, so `material_replacement_tests.cpp` compares whole descriptions and can't miss a field added later; decided keep by the answerer for Material hot reload item 2.F1.
- macOS line in the root readme (concerns no spec): `readme.md` says macOS support has not been tested yet, while `CLAUDE.md` says it has been verified on a Mac; decided keep by the answerer for Material hot reload item 3.F2.
- One pipeline failure setting (change to `renderer`): one "which calls fail" setting in `ForwardingDevice` (`graphics/renderer/tests/forwarding_device.h`) replaces `failCreatePipeline`, `pipelinesAllowed` and `pipelineCallsToFail`, three overlapping ways to make `createPipeline` fail; from Material hot reload item 3.F1.
- Shared die resources (change to `example`): a type in `example/support/die.h` owns the die's buffers, spots' texture and sampler, and a helper there returns the die's `MeshItem`, in place of the copies in `example/mesh/mesh.cpp`, `example/photometric/photometric.cpp` and `example/upscaled/upscaled.cpp`; from Upscaled example item D1.
- Optimised allocation tests of the reload library (change to `material-reload`): the `windows-allocation` preset (`CMakePresets.json`) also builds `ngen_material_reload_tests`, whose two allocation tests get the `allocation` label, so the standard check holds `update` and `render` between checks to no allocation in an optimised build; from One-call material reload item 2.F1.
