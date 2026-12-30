# RHI binding state — Spec

> - **Template:** v1 · **ID:** rhi-binding-state
> - **Status:** built
> - **Blocked by:** [RHI descriptions](../descriptions/descriptions.md), [RHI handles](../handles/handles.md), [Platform](../../../../../platform/documents/specs/platform.md)
> - **Background (not needed to build):** Feature: [RHI](../README.md) · Design: [renderer](../../../design/renderer.md) · Technical: [renderer](../../../technical/renderer.md) · Inputs: none

## Goal

The bind groups, push constants, index buffer and vertex buffers a command list has set within a
frame, and the rules about them: what may be bound, and when a draw has everything it reads. Every
command list shares it, so every backend refuses the same commands with the same messages.

## Scope

**In:**
- `ResourceLiveness` and `BindingState`, with the binding, push-constant and draw rules.
- The vertex and index range checks a draw makes.

**Out (non-goals):**
- Whether the command list is recording or inside a pass, and whether the handle a command is given is live.
- Recording anything: it only checks and remembers.

## Constraints and key decisions

- It is in `ngen_rhi`, under namespace `ngen::rhi`; its checks return
  `std::expected<void, ngen::Error>` and are `[[nodiscard]]`.

## Modules and interfaces

### Binding state  (graphics/rhi/include/ngen/rhi/binding_state.h)

The bind groups, push constants, index buffer and vertex buffers a command list has set, and the
`CommandList` rules about them, for every command list to share as `validate(Barrier, …)` is shared.

**Interface:**
- `class ResourceLiveness` (abstract): `bool isLive(BufferHandle) const`, and likewise for
  `TextureHandle` and `SamplerHandle`; a device implements it over its own handle pools. The
  free function `bool isLive(const ResourceLiveness&, const BindGroupEntry&)` answers for the
  handle its resource names, a range's or a texel buffer's being its buffer. It also has
  `std::optional<TextureDescription> textureDescription(TextureHandle) const`, none for a null or stale
  handle.
- `class BindingState`:
  - `void beginFrame()`: no pipeline and no vertex buffer is bound. `void beginPass(const PassTarget&)`:
    no pipeline is bound in the pass, and no group, push constants or index buffer are set; the
    frame's pipeline and vertex buffers stay bound. `struct PassTarget { PipelineTarget color; bool hasDepth = false; }`
    says what the pass draws to and whether it has depth.
  - `std::expected<void, ngen::Error> bindPipeline(const GraphicsPipelineDescription&)`: binds
    the pipeline for the frame and in the pass, and clears every group and the push constants.
    It copies what the rules need of the pipeline, because the pipeline may be destroyed while
    bound. The description has passed `validate`.
  - `bool pipelineBound() const`: whether a pipeline has been bound in this frame.
  - `bool drawsToPassTarget(const GraphicsPipelineDescription&) const`: whether the pipeline's `targets`
    include the pass's. After a pass has ended it answers for that pass, and before a frame's first pass
    for one that draws to the swap chain.
  - `std::expected<void, ngen::Error> bindGroup(BindingSlot, const BindGroupDescription*, const ResourceLiveness&)`,
    `std::expected<void, ngen::Error> pushConstants(size_t size)`,
    `std::expected<void, ngen::Error> bindIndexBuffer(BufferUsage, uint64_t size, IndexType, uint64_t offset)` and
    `std::expected<void, ngen::Error> bindVertexBuffer(uint32_t binding, BufferUsage, uint64_t size, uint64_t offset)`
    (the last two given the buffer's usage and size; the command list checks the handle),
    `std::expected<void, ngen::Error> draw(uint32_t vertexCount, uint32_t instanceCount, uint32_t firstVertex, uint32_t firstInstance) const` and
    `std::expected<void, ngen::Error> drawIndexed(uint32_t indexCount, uint32_t instanceCount, uint32_t firstIndex, uint32_t firstInstance) const`:
    each checks its rules, and on success records what was set.

**Requirements:**
- A check that fails returns `InvalidArgument` with the message the command list sends to its
  sink, and changes nothing, except a refused `bindPipeline` (below); the command list skips the
  command. Whether the command list is
  recording, and inside a pass, is the command list's to check first.
- `bindPipeline` fails when the pass's target is not one of the pipeline's `targets` (the message
  names the target), then when the pipeline uses depth and the pass has none, or the pass has
  depth and the pipeline does not use it; the message says which. A refused pipeline
  still replaces the one bound before it: it counts as bound in the frame (`pipelineBound()` is
  true, and `draw` checks its targets and
  depth use) but not in the pass, and every group and the push
  constants are cleared, so the draws that follow fail until a matching pipeline is bound. It keeps the binding numbers, strides and attribute extents of the pipeline's `bindings`
  (a binding number below `kMaxVertexBindings`, which `validate` guarantees).
- `bindGroup` fails with no pipeline bound in the pass, for a slot that is not a `BindingSlot`,
  for a null group (the command list passes none for a null or stale handle), for a group one of
  whose resources has been destroyed (the message names the binding), and for a group whose
  layout differs from the bound pipeline's layout at that slot. Layouts are equal when their
  bindings are equal in order.
- `pushConstants` fails with no pipeline bound in the pass, or when `size` is not exactly the
  bound pipeline's `pushConstantSize`; a pipeline with `pushConstantSize` 0 accepts a
  `size` of 0.
- `bindIndexBuffer` fails for a buffer lacking `BufferUsage::Index` (the message names the
  usage), or an offset at or past the buffer's size or not a multiple of the index size.
- `bindVertexBuffer` fails for a buffer lacking `BufferUsage::Vertex`, an offset at or past the
  buffer's size, or a binding at or past `kMaxVertexBindings` (the message names the binding),
  checked in that order. A bound vertex buffer stays bound for the rest of the frame, across
  passes and pipeline binds.
- `draw` fails, checked in this order:
  - with no pipeline bound in the frame (`draw: no pipeline is bound`);
  - while the bound pipeline has no target that is the pass's, or its depth use does not match the
    pass's, which a pipeline bound in an earlier pass can cause, because a GPU cannot draw with a pipeline made for an incompatible
    pass;
  - after a refused `bindPipeline`, when the pass's target and depth use match the refused
    pipeline's, with a message that names that refusal;
  - while a binding of the pipeline's `bindings` has no vertex buffer bound in the frame (the
    message names the binding);
  - while a slot whose layout in the bound pipeline is non-empty has no group bound in the pass;
  - while the pipeline's `pushConstantSize` is above 0 and no push constants were set in the pass
    since it was bound;
  - then the range checks below.
- A binding's *extent* is the largest `offset + formatSize(format)` of the pipeline's attributes
  on it, 0 with none. A draw reads, from each of the pipeline's bindings with an extent above 0,
  `n` elements from element `f`: for a per-vertex binding `vertexCount` from `firstVertex`, for a
  per-instance one `instanceCount` from `firstInstance`. With `n` above 0 the draw fails, naming
  the binding, unless `bufferOffset + (f + n − 1) × stride + extent` is at most the buffer's
  size, computed so an overflow counts as past the end. `draw` checks the per-vertex bindings,
  then the per-instance ones.
- `drawIndexed` fails with no index buffer bound in the pass, and is otherwise checked as `draw`
  is, except that it makes the range check for per-instance bindings only, because which vertices
  it reads depends on the indices. Then, with `indexCount` above 0, it fails unless
  `indexOffset + (firstIndex + indexCount) × indexSize` is at most the index buffer's size.

**Acceptance:**
- In a pass drawing to `TextureTarget{R16G16B16A16Float, 1}`, `bindPipeline` of a pipeline with the default
  `targets`, and of one made for that format with 4 samples, each fail naming the target; one listing the
  pass's target beside `SwapChainTarget` is bound, there and in a swap chain pass.
