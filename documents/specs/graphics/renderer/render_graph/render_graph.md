# Render graph — Spec

> - **Template:** v1 · **ID:** render-graph
> - **Status:** built
> - **Blocked by:** [RHI](../../rhi.md)
> - **Background (not needed to build):** Feature: [Renderer](../README.md) · Design: [renderer](../../../../design/renderer.md) · Technical: [renderer](../../../../technical/renderer.md) · Inputs: none

## Goal

The render graph holds one frame's passes. Each pass declares the colour target it writes and
the resources it reads. The graph orders the passes, works out every barrier between them and
how each pass loads and stores its target, and records the frame onto an RHI `CommandList`.
Nothing that uses the graph writes a barrier or chooses a load op.

## Scope

**In:**
- Resources imported into the graph with their current state.
- Passes with an order key, one colour target, the resources they read, and a record
  callback.
- Compiling: pass order, barriers, and each pass's `ColorTarget`, as data.
- Executing the compiled frame onto a `CommandList`.

**Out (non-goals):**
- Resources the graph creates itself (transient targets), and memory aliasing.
- Culling passes whose output nothing uses.
- Depth attachments, and more than one colour target per pass.
- Recording passes on several threads.

## Constraints and key decisions

- Every public type is in namespace `ngen::renderer`. Public headers live under
  `ngen_renderer/include/ngen/renderer/` and are included as `<ngen/renderer/…>`.
- The CMake target is `ngen_renderer`, alias `ngen::renderer`, depending on `ngen::rhi`. It
  takes no other dependency. The test target is `ngen_renderer_tests`, using GoogleTest and
  `ngen::rhi`'s `FakeDevice`.
- Functions that can fail return `[[nodiscard]] std::expected<T, ngen::Error>`. No exceptions.
- A graph describes one frame. It is filled, compiled or executed, then cleared for the next
  frame.

## Modules and interfaces

### RenderGraph  (ngen_renderer/include/ngen/renderer/render_graph.h)

Owns one frame's passes and resources, and turns their declarations into an ordered frame
with every barrier and load op decided.

**Interface:**
- `struct ResourceId { uint32_t index; }`, comparable with `==`.
- `struct ColorWrite { ResourceId target; std::optional<std::array<float, 4>> clear; }`: the
  pass's colour target, cleared to `clear` when it is given. `target` starts as an id no graph
  issues (`UINT32_MAX`), so a pass that never sets it fails to compile.
- `struct PassDescription { std::string name; int32_t order = 0; ColorWrite color; std::vector<ResourceId> reads; std::function<void(rhi::CommandList&)> record; }`
- `struct CompiledPass { std::string name; std::vector<rhi::Barrier> barriers; rhi::ColorTarget colorTarget; }`:
  the barriers recorded before the pass, and its colour target.
- `struct CompiledGraph { std::vector<CompiledPass> passes; }`
- `class RenderGraph`:
  - `ResourceId importTarget(rhi::BarrierTarget, rhi::ResourceState current)`
  - `void addPass(PassDescription)`
  - `std::expected<CompiledGraph, ngen::Error> compile() const`
  - `std::expected<void, ngen::Error> execute(rhi::CommandList&) const`: compiles, then, for
    each pass in order, records its barriers, `beginRendering(colorTarget)`, its `record`
    callback and `endRendering`. A pass with no `record` callback still records its barriers,
    `beginRendering` and `endRendering`. When compiling fails it records nothing, and its
    error is returned ahead of any other.
  - `void clear()`: removes every pass and resource.

**Requirements:**
- **Order:** passes run in ascending `order`, and passes with equal `order` run in the order
  they were added.
- **States:** a pass uses its colour target in `ColorAttachment` and each read in
  `ShaderRead`. Each resource starts in the state it was imported with.
- **Barriers:** before each pass, for each resource it uses, the graph adds one barrier from
  the resource's state to the state the pass uses it in when the two differ, or when an
  earlier pass wrote the resource. A read leaves the resource unwritten, so a read following a
  read in the same state needs none. A
  pass's barriers are in the order: colour target first, then its reads in declared order.
- **Load:** `Clear` with the given colour when `clear` is set; otherwise `Load` when the
  target has defined contents (an earlier pass wrote it, or it was imported in a state other
  than `Undefined`); otherwise `DontCare`. **Store:** always `Store`, because every resource is
  imported and outlives the frame.
- `compile` returns `InvalidArgument`, naming the pass, when: a pass name is empty or used
  twice; a pass names a `ResourceId` the graph did not issue; a pass reads its own colour
  target; a pass reads a resource with no defined contents at that point; or a pass reads the
  swap chain image or the swap chain's depth image, because the RHI never lets shaders read
  them; or a pass's colour target is the depth image, because it cannot be rendered to as
  colour, checked right after the target's id is found issued. A pass with an empty name is
  named `#<its add index>`. Passes are checked in the order they run, and the first failing
  pass is the one reported; a read is checked for an issued id, then being the pass's own
  target, then defined contents, then being a swap chain image. A pass whose colour target
  was never set fails as naming an id the graph did not issue.
- A `TestImage` import may be read by a pass's shaders and rendered to as colour; the swap
  chain image may not be read, and the depth image may be neither.
- `execute` of a graph with a pass that writes or reads a `TestImage` import returns
  `InvalidArgument` naming the first such pass in run order, and records nothing, because no
  device has an image behind a `TestImage`; the swap chain image and its depth image both have
  one.
- The graph adds no barrier after the last pass: the resource's final state is left to the
  caller.

**Acceptance:**
- With the swap chain image imported as `Undefined`, a pass "a" with `order` 2 writing it and
  a pass "b" with `order` 1 writing it with `clear` (0, 0, 0, 1): `compile` gives "b" then "a".
  "b" has barrier `{SwapChainImage, Undefined, ColorAttachment}` and target `Clear` (0, 0, 0,
  1), `Store`. "a" has barrier `{SwapChainImage, ColorAttachment, ColorAttachment}` and target
  `Load`, `Store`.
- Two passes with equal `order` run in the order they were added.
- One pass writing an `Undefined` import with no `clear` gets `DontCare`; writing an import in
  `ColorAttachment` with no `clear`, it gets `Load` and no barrier.
- A pass reading an `Undefined` import that no earlier pass writes, and a second pass named
  like the first, each make `compile` return `InvalidArgument` naming the pass.
- `execute` onto a `FakeDevice` frame records, for the first acceptance's graph: the "b"
  barrier, `beginRendering(Clear)`, the commands "b" records, `endRendering`, the "a" barrier,
  `beginRendering(Load)`, the commands "a" records, `endRendering`, and nothing else.
- With the swap chain image imported as `Undefined` and `TestImage{1}` imported as `Undefined`:
  a pass "w" (`order` 1) writing the test image, then a pass "r" (`order` 2) writing the swap
  chain image and reading the test image, compiles to "w" with barrier
  `{TestImage{1}, Undefined, ColorAttachment}`, then "r" with barriers
  `{SwapChainImage, Undefined, ColorAttachment}` then `{TestImage{1}, ColorAttachment,
  ShaderRead}`, in that order.
- With `TestImage{1}` imported as `ShaderRead`, two passes writing the swap chain image and each
  reading the test image give the first pass no barrier on the test image and the second none
  either.
- A pass reading `TestImage{1}` imported as `ShaderRead` while writing it as its colour target
  makes `compile` return `InvalidArgument` naming the pass; so does a pass reading the swap
  chain image imported as `ColorAttachment`.
- `execute` onto a `FakeDevice` frame of the graph with passes "w" and "r" above returns
  `InvalidArgument` naming "w", and the frame records no command.

## Pending changes


### Depth attachments  [draft]

**Blocked by:** [RHI](../../rhi.md)
**Milestone:** [Lit meshes (forward)](../../../README.md)

**Brief:** A pass can declare a depth attachment beside its colour target. The graph tracks the
depth image's state, inserts its barriers, and chooses its load and store ops as it does for
colour: the first pass to use it in a frame clears it, later passes load it, and its contents are
not stored past the last pass that uses it.

**Changes:**
- **Add** (RenderGraph): to be written once `RHI` › `Depth targets` settles how a depth image is named and owned
(its questions). They will cover: the pass's optional depth attachment and whether it writes or
only tests; importing the depth image; ordering and barriers for it; the compiled pass's depth
load/store ops and clear value; and acceptance on `FakeDevice` for one pass, two passes sharing
depth, and a pass without depth after one with it.

**Read first:** `ngen_renderer/include/ngen/renderer/render_graph.h` and its source.

**Done when:**
- *Agent-checkable:* every requirement and acceptance criterion in *Changes* is covered by a
  test · the Windows build and tests pass, existing ones each checking what it checked.
- *Human check:* none; the mesh example shows it at the milestone check.

**Delegation:** Sonnet implementer, full review. Barrier logic every pass relies on.

**Unanswered questions:**
- Waits on `RHI` › `Depth targets`' questions (who owns the depth image, and its barrier target),
  then is written from them; it adds none of its own.
