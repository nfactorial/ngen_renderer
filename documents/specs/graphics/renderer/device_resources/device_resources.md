# Device resources — Spec

> - **Template:** v1 · **ID:** device-resources
> - **Status:** built
> - **Blocked by:** [RHI](../../rhi/rhi.md)
> - **Background (not needed to build):** Feature: [Renderer](../README.md) · Design: [renderer](../../../../design/renderer.md) · Technical: [renderer](../../../../technical/renderer.md) · Inputs: none

## Goal

`DeviceResources` owns buffers, bind groups, pipelines and shaders created on one RHI device, and
destroys them together, in a safe order, when it is destroyed.

## Scope

**In:**
- Recording handles as they are created, and destroying them all.

**Out (non-goals):**
- Textures and samplers.
- Creating resources, and destroying one of those recorded on its own.

## Constraints and key decisions

- It is internal to `ngen_renderer` (under `ngen_renderer/source/`), in namespace `ngen::renderer`.

## Modules and interfaces

### DeviceResources  (ngen_renderer/source/device_resources.h)

Owns the handles recorded in it, all from the device it was made on.

**Interface:**
- `DeviceResources()` owns nothing; `explicit DeviceResources(rhi::Device&)` is made on a device,
  which it does not own and which must outlive it.
- `struct Room { size_t buffers = 0; size_t groups = 0; size_t pipelines = 0; size_t shaders = 0; }` and
  `void reserve(const Room&)`: makes room for that many more handles of each kind.
- `void add(rhi::BufferHandle)`, and likewise for `BindGroupHandle`, `PipelineHandle` and
  `ShaderHandle`: takes ownership of the handle. Only valid on one made on a device.

**Requirements:**
- It is move-only, and a moved-from or default-constructed one owns nothing.
- When it is destroyed, or assigned to, it destroys every handle it holds: bind groups first, then
  pipelines, then buffers, then shaders.
- `add` records a handle as given, neither de-duplicating it nor checking it for null. A caller
  reserves room for the handles it is about to create before creating them, so recording one never
  fails once it exists.

**Acceptance (against `FakeDevice`):**
- One that has recorded two buffers, a bind group, a shader and a pipeline leaves `liveBuffers()`,
  `liveBindGroups()`, `liveShaders()` and `livePipelines()` as they were before they were created
  once it is destroyed, `completeFrames()` and the next `beginFrame` have run, and destroys the bind
  group, then the pipeline, then the buffers, then the shader; one moved from destroys nothing, and
  the one moved to destroys all five.

## Pending changes

### Samplers  [ready]

**Blocked by:** [Tone mapper](../../tone_mapper.md)
**Milestone:** [Photometric lighting](../../../README.md)

**Brief:** `DeviceResources` owns samplers as it owns its other handles, and `ToneMapper` holds one in place of a destructor of its
own for its shader, pipeline and sampler. The tone mapper's public interface and behaviour stay as they are.

**Changes:**
- **Replace** (Goal): "owns buffers, bind groups, pipelines and shaders created" with "owns buffers, bind groups, pipelines,
  samplers and shaders created".
- **Replace** (Scope, Out): "- Textures and samplers." with "- Textures."
- **Replace** (DeviceResources, Interface): "size_t shaders = 0;" with "size_t shaders = 0; size_t samplers = 0;".
- **Replace** (DeviceResources, Interface): "likewise for `BindGroupHandle`, `PipelineHandle` and `ShaderHandle`" with "likewise for
  `BindGroupHandle`, `PipelineHandle`, `ShaderHandle` and `SamplerHandle`".
- **Replace** (DeviceResources, Requirements): "bind groups first, then pipelines, then buffers, then shaders." with "bind groups
  first, then pipelines, then buffers, then samplers, then shaders."
- **Replace** (DeviceResources, Acceptance): "two buffers, a bind group, a shader and a pipeline leaves `liveBuffers()`,
  `liveBindGroups()`, `liveShaders()` and `livePipelines()`" with "two buffers, a bind group, a sampler, a shader and a pipeline leaves
  `liveBuffers()`, `liveBindGroups()`, `liveSamplers()`, `liveShaders()` and `livePipelines()`"; "then the buffers, then the shader;"
  with "then the buffers, then the sampler, then the shader;"; and "destroys all five." with "destroys all six."
- **Add** (DeviceResources, Acceptance): "- With one handle of each kind recorded, once `reserve` has made room for two more of each,
  recording two more of each allocates nothing on the heap."
- **Add** (DeviceResources, Acceptance): "- One made by moving from one that holds a handle of each kind, a sampler included, destroys them
  all when it is destroyed. Assigning that one to another that holds handles of its own destroys the handles the other held, and
  those moved in stay live until it is destroyed."
- **Add** (tone-mapper › header, *Blocked by*): the link to [Device resources](renderer/device_resources/device_resources.md).
- **Add** (tone-mapper › Constraints, after the item on the renderer neither making nor running one): "- Its shader, pipeline and
  sampler are owned through the [Device resources](renderer/device_resources/device_resources.md) spec's `DeviceResources`, held in its hidden implementation
  because `DeviceResources` is internal to `ngen_renderer`."
- **Replace** (the [Renderer index](../README.md) › Specs, this spec's line): "the owner of the buffers, bind groups, pipelines and
  shaders" with "the owner of the buffers, bind groups, pipelines, samplers and shaders".

**Read first:** `ngen_renderer/source/device_resources.h`, `ngen_renderer/source/device_resources.cpp`,
`ngen_renderer/source/tone_mapper.cpp`, `ngen_renderer/tests/renderer_device_resources_tests.cpp`,
`ngen_renderer/tests/tone_mapper_tests.cpp`.

**Touchpoints:**

| Path / symbol | Create / modify | Kind |
|---|---|---|
| `ngen_renderer/source/device_resources.h`, `ngen_renderer/source/device_resources.cpp` | modify | code |
| `ngen_renderer/source/tone_mapper.cpp` `ToneMapper::Impl`, `ToneMapper::create` | modify | code |
| `ngen_renderer/tests/renderer_device_resources_tests.cpp` | modify | code |

**Fixed:** the names above, `samplers` being `Room`'s last member. `tone_mapper.h` stays as it is.
**Free:** how `ToneMapper::Impl` keeps the pipeline and sampler handles it uses.
**Guardrails:**
- `ToneMapper::create` reserves room for all three handles before it creates the first, and records each as soon as it exists.
- `ToneMapper::Impl` owns nothing itself, so it declares no destructor, copy or move.
- The move operations and `release` handle the samplers as they do the other kinds.
- The comment on `DeviceResources` names samplers and their place in the order.

**Done when:**
- *Agent-checkable:* every acceptance criterion in Changes is covered by a test · the tone mapper's tests still pass, each checking
  what it checked · `ngen_renderer/source/tone_mapper.cpp` calls no `destroy` · CLAUDE.md's checks pass for the machine in use.
- *Human check:* run `example_photometric` and close it: it looks as before and prints nothing.

**Delegation:** Sonnet implementer, full review: ownership code that every part of the renderer relies on.
