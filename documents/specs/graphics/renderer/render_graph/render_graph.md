# Render graph — Spec

> - **Template:** v1 · **ID:** render-graph
> - **Status:** built
> - **Blocked by:** [RHI](../../rhi/rhi.md), [RHI barriers](../../rhi/barriers/barriers.md)
> - **Background (not needed to build):** Feature: [Renderer](../README.md) · Design: [renderer](../../../../design/renderer.md) · Technical: [renderer](../../../../technical/renderer.md) · Inputs: none

## Goal

The render graph holds one frame's passes. Each pass declares the colour target it writes, an
optional depth attachment, and the resources it reads. The graph orders the passes, works out every barrier between them and
how each pass loads and stores its targets, and records the frame onto an RHI `CommandList`.
Nothing that uses the graph writes a barrier or chooses a load op.

## Scope

**In:**
- Resources imported into the graph with their current state.
- Passes with an order key, one colour target, an optional depth attachment, the resources
  they read, and a record callback.
- Compiling: pass order, barriers, and each pass's `ColorTarget` and `DepthTarget`, as data.
- Executing the compiled frame onto a `CommandList`.

**Out (non-goals):**
- Resources the graph creates itself (transient targets), and memory aliasing.
- Culling passes whose output nothing uses.
- More than one colour target per pass, and depth a pass only tests: every depth use counts as
  a write.
- Recording passes on several threads.

## Constraints and key decisions

- Every public type is in namespace `ngen::renderer`. Public headers live under
  `ngen_renderer/include/ngen/renderer/` and are included as `<ngen/renderer/…>`.
- The CMake target is `ngen_renderer`, alias `ngen::renderer`, depending on `ngen::rhi`. It
  takes no other dependency. The test target is `ngen_renderer_tests`, using GoogleTest,
  `ngen::rhi`'s `FakeDevice` and the target's shared check of what an error's message mentions.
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
- `struct DepthWrite { ResourceId target; float clearDepth = 0; bool clear = false; }`: the pass's
  depth attachment, cleared to `clearDepth` when `clear` is set or the pass is the first in the frame to use
  `target` as depth.
  `target` starts as an id no graph issues (`UINT32_MAX`), as `ColorWrite`'s does.
- `struct PassDescription { std::string name; int32_t order = 0; ColorWrite color; std::optional<DepthWrite> depth; std::vector<ResourceId> reads; std::function<void(rhi::CommandList&)> record; }`:
  a pass without `depth` has no depth.
- `struct CompiledPass { std::string name; std::vector<rhi::Barrier> barriers; rhi::ColorTarget colorTarget; std::optional<rhi::DepthTarget> depthTarget; }`:
  the barriers recorded before the pass, its colour target, and its depth target, set exactly
  when the pass has depth.
- `struct CompiledGraph { std::vector<CompiledPass> passes; }`
- `class RenderGraph`:
  - `ResourceId importTarget(rhi::BarrierTarget, rhi::ResourceState current)`
  - `void addPass(PassDescription)`
  - `std::expected<CompiledGraph, ngen::Error> compile() const`
  - `std::expected<void, ngen::Error> execute(rhi::CommandList&) const`: compiles, then, for
    each pass in order, records its barriers, `beginRendering(colorTarget, depth)`, `depth` pointing at the pass's
    depth target when it has one and `nullptr` otherwise, its `record`
    callback and `endRendering`. A pass with no `record` callback still records its barriers,
    `beginRendering` and `endRendering`. When compiling fails it records nothing, and its
    error is returned ahead of any other.
  - `void clear()`: removes every pass and resource.

**Requirements:**
- **Order:** passes run in ascending `order`, and passes with equal `order` run in the order
  they were added.
- **States:** a pass uses its colour target in `ColorAttachment`, its depth target in
  `DepthAttachment` and each read in `ShaderRead`. Each resource starts in the state it was imported with.
- **Barriers:** before each pass, for each resource it uses, the graph adds one barrier from
  the resource's state to the state the pass uses it in when the two differ, or when an
  earlier pass wrote the resource. A read leaves the resource unwritten, so a read following a
  read in the same state needs none. A pass's depth target is a resource it uses, and every depth use writes it, so a
  pass after one that used the same depth target gets `{target, DepthAttachment,
  DepthAttachment}`. A pass's barriers are in the order: colour target, then depth target, then
  its reads in declared order.
- **Load:** `Clear` with the given colour when `clear` is set; otherwise `Load` when the
  target has defined contents (an earlier pass wrote it, or it was imported in a state other
  than `Undefined`); otherwise `DontCare`. **Store:** always `Store`, because every resource is
  imported and outlives the frame.
- **Depth load:** `Clear` with the pass's `clearDepth` when its `clear` is set, or when
  no earlier pass in run order used the target as depth, whatever state it was imported in; otherwise
  `Load`. **Depth store:**
  `Store` when the next pass in run order to use the same target loads it as depth, reads it, or has it
  as colour target with load `Load`; otherwise `DontCare`, because no depth contents outlive the
  frame. A pass without depth leaves the depth target's tracking as it was.
- `compile` returns `InvalidArgument`, naming the pass, when: a pass name is empty or used
  twice; a pass names a `ResourceId` the graph did not issue; a pass reads its own colour
  target; a pass reads a resource with no defined contents at that point; or a pass reads the
  swap chain image or the swap chain's depth image, because the RHI never lets shaders read
  them, the message naming which of the two it reads; or a pass's colour target cannot be rendered to as
  colour, the message naming the target, checked right after the target's id is found issued. For a pass with depth, it also
  returns `InvalidArgument` when: its depth target is an id the graph did not issue; it cannot be
  rendered to as depth, the message naming the target; it is the pass's own colour
  target; its `clearDepth` is not finite or is outside 0 to 1; a read is the pass's own depth
  target. The depth checks run in that order, right after the colour target's and before the
  reads. A pass with an empty name is named `#<its add index>`. Passes are checked in the order they run, and the first failing
  pass is the one reported; a read is checked for an issued id, then being the pass's own
  colour target, then its own depth target, then defined contents, then being a swap chain image. A pass whose colour target
  was never set fails as naming an id the graph did not issue, and so does a `DepthWrite` whose
  target was never set.
- `compile` returns `InvalidArgument` when an import is a null `TextureHandle`, whether or not a
  pass uses it, because a null `texture` in a `ColorTarget` or `DepthTarget` means the swap chain's
  image. The message is `compile: a null texture is imported`.
- `compile` returns `InvalidArgument` when two imports name the same `BarrierTarget`, because
  one image has one state track: the message is `compile: <target> is imported twice`, with
  `<target>` its traits' `spelling`. Imports are checked in
  the order they were made, each for being a null texture and then for repeating an earlier one,
  and the first that fails is the one reported. They are checked before any pass, so a failing
  import is reported ahead of a pass's error, and `execute` then records nothing, as for
  any compile error. Two `BarrierTarget` values are the same target when they compare equal, so
  different `TestImage` ids are different targets.
- A `TestImage` or texture import may be read by a pass's shaders and rendered to as colour or as
  depth; the swap chain image may be rendered to as colour only, and the depth image as depth only. A
  pass's `ColorTarget` and `DepthTarget` hold the texture its target names. That a texture is a render
  target of the right kind, and that a pass's two targets match, is checked by the command list.
- `execute` of a graph with a pass that writes, reads or uses as depth a `TestImage` import returns
  `InvalidArgument` naming the first such pass in run order, and records nothing, because no
  device has an image behind a `TestImage`; every other target has one.
- The graph adds no barrier after the last pass: the resource's final state is left to the
  caller.
- What the graph needs to know of a target (what it is called, whether it can be read, rendered to or
  executed on) comes from the [RHI barriers](../../rhi/barriers/barriers.md) spec's `barrierTargetTraits`.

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
- With the swap chain image and the depth image each imported as `Undefined`, one pass writing
  the swap chain image with depth `{depth, 0}` compiles to barriers
  `{SwapChainImage, Undefined, ColorAttachment}` then
  `{SwapChainDepth, Undefined, DepthAttachment}`, and depth target `{Clear, DontCare, 0}`.
- Adding a second pass "b" with `order` 2, writing the swap chain image with depth
  `{depth, 0.5}`, gives the first pass depth target `{Clear, Store, 0}`, and "b" barriers
  `{SwapChainImage, ColorAttachment, ColorAttachment}` then
  `{SwapChainDepth, DepthAttachment, DepthAttachment}` and depth target `{Load, DontCare, 0.5}`.
- With the depth image imported as `DepthAttachment`, a single pass using it gets depth `Clear`
  and no depth barrier.
- A pass with depth followed by a pass without: the second has no depth target and no depth
  barrier, and the first's depth store is `DontCare`. Then a third pass with the same depth
  gets `Load`, the barrier `{SwapChainDepth, DepthAttachment, DepthAttachment}`, and the
  first's store becomes `Store`.
- With a `TestImage` imported as `Undefined`, a pass writing the swap chain image with that
  image as depth `{image, 0}`, then a pass reading it, gives the first pass depth target
  `{Clear, Store, 0}` and the reader the barrier `{TestImage, DepthAttachment, ShaderRead}`.
  The same holds with the second pass instead having that image as colour target with no
  clear: the first's store is `Store` and the second's colour load is `Load`.
- Each of these makes `compile` return `InvalidArgument` naming the pass: a `DepthWrite` with
  an unissued target; the swap chain image as depth target; one `TestImage` import as both
  colour and depth target; `clearDepth` 1.5, and NaN; a read of the pass's own depth target (a
  `TestImage` imported as `ShaderRead`).
- `execute` onto a `FakeDevice` frame of the two-pass depth graph above records: the first
  pass's two barriers, `BeginRenderingCommand` with its colour target and depth
  `{Clear, Store, 0}`, `endRendering`, "b"'s two barriers, `BeginRenderingCommand` with depth
  `{Load, DontCare, 0.5}`, `endRendering`, and nothing else, and the sink receives no warning
  or error.
- With the swap chain image imported twice (as `Undefined` and as `ColorAttachment`) and one pass
  writing the first import, `compile` returns `InvalidArgument` naming `SwapChainImage`;
  `TestImage{1}` and `TestImage{2}` imported once each compile, and `TestImage{1}` imported twice
  returns `InvalidArgument` naming `TestImage{1}`. `execute` onto a `FakeDevice` frame of the
  first graph records no command.
- With a null `TextureHandle` imported as `ShaderRead` and the swap chain image as `Undefined`,
  `compile` returns `InvalidArgument` with the message `compile: a null texture is imported` for
  each of: one pass writing the null import; one pass writing the swap chain image with the null
  import as depth; one reading it; and one that writes the swap chain image and doesn't use it.
  `execute` onto a `FakeDevice` frame of each records no command.
- A null texture imported twice gives that message. `TestImage{1}` imported twice and then a null
  texture gives the message naming `TestImage{1}`; the null texture imported first gives the null
  texture's.

With t a 64 × 32 `R16G16B16A16Float` render target and d a `Depth` one of its size:

- With t and d imported as `ShaderRead` and the swap chain image as `Undefined`, a pass "view" writing t with
  `clear` and depth `{d, 0}`, then a pass "main" writing the swap chain image and reading t, compiles to: "view"
  with barriers `{t, ShaderRead, ColorAttachment}` then `{d, ShaderRead, DepthAttachment}`, colour target
  `Clear`, `Store` of texture t, and depth target `{Clear, DontCare, 0}` of texture d; "main" with barriers
  `{SwapChainImage, Undefined, ColorAttachment}` then `{t, ColorAttachment, ShaderRead}`. `execute` onto a
  `FakeDevice` frame records them with no `Warning` or `Error` message.
- Two passes with depth d, the second with `clear` set, give the first depth `{Clear, DontCare, 0}` and the
  second `{Clear, DontCare, 0}` after the barrier `{d, DepthAttachment, DepthAttachment}`. Without `clear`
  they give `{Clear, Store, 0}` and `{Load, DontCare, 0}`.
- t imported twice makes `compile` return `InvalidArgument` naming its spelling.

## Pending changes

### Reused graph storage  [ready]

**Blocked by:** [Example application](../../../examples/example.md) › `Frame allocation test`
**Milestone:** [Zero-allocation frames](../../../README.md)

**Brief:** A graph that is cleared and filled again uses the storage of the frames before: its passes with their names and
reads, its resources, and what compiling makes.

**Changes:**
- **Replace** (RenderGraph, Interface): "`void addPass(PassDescription)`" with "`void addPass(const PassDescription&)`:
  copies it into storage the graph keeps, so a caller can fill one `PassDescription` again for the next pass"
- **Replace** (RenderGraph, Interface): "`std::expected<void, ngen::Error> execute(rhi::CommandList&) const`: compiles,"
  with "`std::expected<void, ngen::Error> execute(rhi::CommandList&)`: compiles into storage the graph keeps,"
- **Replace** (RenderGraph, Interface): "`void clear()`: removes every pass and resource." with "`void clear()`: removes
  every pass and resource, keeping their storage for the next frame."
- **Add** (RenderGraph, Requirements): Once frames have grown its storage, clearing the graph, filling it with as many
  imports and passes, of names, reads and barriers no longer, and executing it allocates nothing, provided each `record`
  callback is one its `std::function` holds without allocating.
- **Add** (RenderGraph, Acceptance): A graph executed, cleared, then filled with fewer passes that have other names, no
  depth, no reads and no `record`, compiles to those passes alone, with nothing left of the first frame's.

**Read first:** `ngen_renderer/include/ngen/renderer/render_graph.h`, `ngen_renderer/source/render_graph.cpp`.

**Touchpoints:**

| Path / symbol | Create / modify | Kind |
|---|---|---|
| `ngen_renderer/include/ngen/renderer/render_graph.h`, `ngen_renderer/source/render_graph.cpp` | modify | code |
| `ngen_renderer/tests/render_graph_tests.cpp` | modify | code |

**Fixed:** `compile() const` still returns a `CompiledGraph` of its own, and every message, order, barrier and load op is
as before. `compile` and `execute` share one implementation of the compiling.
**Free:** how storage is kept for passes beyond the current count, and the tests.
**Guardrails:**
- Clearing a vector of passes destroys their strings and vectors: keep the elements and a count of those in use, and
  reset each one's fields when it is used again.
- `std::ranges::stable_sort` allocates a buffer for longer inputs: sort without one, by `order` and then by the order added.
- The check for repeated names compares the kept names; a set allocates a node for each.

**Done when:**
- *Agent-checkable:* every requirement and acceptance criterion in Changes is covered by a test, the allocation requirement
  aside, which the renderer's `Reused frame storage` shows · tests and build pass, existing ones each checking what it
  checked
- *Human check:* none: nothing reuses a graph until `Reused frame storage`.

**Delegation:** Sonnet implementer, full review. Every barrier of a frame comes from this code.
