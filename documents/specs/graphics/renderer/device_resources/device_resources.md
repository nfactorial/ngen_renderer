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
