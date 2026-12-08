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


### Depth attachments  [ready]

**Blocked by:** [RHI](../../rhi.md)
**Milestone:** [Lit meshes (forward)](../../../README.md)

**Brief:** A pass can declare a depth attachment beside its colour target. The graph tracks the
depth image's state, inserts its barriers, and chooses its load and store ops: the first pass to
use it in a frame clears it, later passes load it, and its contents are not stored past the last
pass that uses it.

**Changes:**
- **Replace** (Scope, In): "Passes with an order key, one colour target, the resources they
  read, and a record callback." with "Passes with an order key, one colour target, an optional
  depth attachment, the resources they read, and a record callback."
- **Replace** (Scope, In): "Compiling: pass order, barriers, and each pass's `ColorTarget`, as
  data." with "Compiling: pass order, barriers, and each pass's `ColorTarget` and `DepthTarget`,
  as data."
- **Replace** (Scope, Out): "Depth attachments, and more than one colour target per pass." with
  "More than one colour target per pass, and depth a pass only tests: every depth use counts as
  a write."
- **Add** (RenderGraph, Interface), after `ColorWrite`:
  `struct DepthWrite { ResourceId target; float clearDepth = 0; }`: the pass's depth attachment,
  cleared to `clearDepth` when the pass is the first in the frame to use `target` as depth.
  `target` starts as an id no graph issues (`UINT32_MAX`), as `ColorWrite`'s does.
- **Replace** (RenderGraph, Interface): "ColorWrite color; std::vector<ResourceId> reads;" in
  `PassDescription` with "ColorWrite color; std::optional<DepthWrite> depth; std::vector<ResourceId> reads;";
  a pass without `depth` has no depth.
- **Replace** (RenderGraph, Interface): "rhi::ColorTarget colorTarget; }`:
  the barriers recorded before the pass, and its colour target." with "rhi::ColorTarget colorTarget; std::optional<rhi::DepthTarget> depthTarget; }`:
  the barriers recorded before the pass, its colour target, and its depth target, set exactly
  when the pass has depth."
- **Replace** (RenderGraph, Interface, `execute`): "`beginRendering(colorTarget)`" with
  "`beginRendering(colorTarget, depth)`, `depth` pointing at the pass's depth target when it has
  one and `nullptr` otherwise".
- **Replace** (RenderGraph, Requirements, *States*): "a pass uses its colour target in
  `ColorAttachment` and each read in `ShaderRead`." with "a pass uses its colour target in
  `ColorAttachment`, its depth target in `DepthAttachment` and each read in `ShaderRead`."
- **Replace** (RenderGraph, Requirements, *Barriers*): "A pass's barriers are in the order:
  colour target first, then its reads in declared order." with "A pass's depth target is a
  resource it uses, and every depth use writes it, so a pass after one that used the same depth
  target gets `{target, DepthAttachment, DepthAttachment}`. A pass's barriers are in the order:
  colour target, then depth target, then its reads in declared order."
- **Add** (RenderGraph, Requirements), after *Load* and *Store*: **Depth load:** `Clear` with the
  pass's `clearDepth` when no earlier pass in run order used the target as depth, whatever state
  it was imported in; otherwise `Load`. **Depth store:** `Store` when a later pass in run order
  uses the same target as depth; otherwise `DontCare`, because no depth contents outlive the
  frame.
- **Replace** (RenderGraph, Requirements): "or a pass's colour target is the depth image, because
  it cannot be rendered to as colour, checked right after the target's id is found issued." is
  kept, and the list gains, for a pass with depth: its depth target is an id the graph did not issue; it is the swap chain image, because
  that cannot be rendered to as depth; it is the pass's own colour target; its `clearDepth` is not
  finite or is outside 0 to 1; a read is the pass's own depth target. The depth checks run in
  that order, right after the colour target's and before the reads; a read is checked for being
  the pass's own depth target right after being its own colour target. A `DepthWrite` whose
  target was never set fails as naming an id the graph did not issue.
- **Replace** (RenderGraph, Requirements): "A `TestImage` import may be read by a pass's shaders
  and rendered to as colour; the swap chain image may not be read, and the depth image may be
  neither." with "A `TestImage` import may be read by a pass's shaders and rendered to as colour
  or as depth; the swap chain image may be rendered to as colour only, and the depth image as
  depth only."
- **Replace** (RenderGraph, Requirements, `execute`): "a pass that writes or reads a `TestImage`
  import" with "a pass that writes, reads or uses as depth a `TestImage` import".
- **Add** (RenderGraph, Acceptance):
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
  - A pass without depth compiles with no `depthTarget`.
  - Each of these makes `compile` return `InvalidArgument` naming the pass: a `DepthWrite` with
    an unissued target; the swap chain image as depth target; one `TestImage` import as both
    colour and depth target; `clearDepth` 1.5, and NaN; a read of the pass's own depth target (a
    `TestImage` imported as `ShaderRead`).
  - `execute` onto a `FakeDevice` frame of the two-pass graph above records: the first pass's two
    barriers, `BeginRenderingCommand` with its colour target and depth `{Clear, Store, 0}`,
    `endRendering`, "b"'s two barriers, `BeginRenderingCommand` with depth
    `{Load, DontCare, 0.5}`, `endRendering`, and nothing else, and the sink receives no warning
    or error.
  - `execute` of a graph whose only pass writes the swap chain image and uses a `TestImage` as
    depth returns `InvalidArgument` naming it, and the frame records no command.

**Read first:** `ngen_renderer/include/ngen/renderer/render_graph.h`,
`ngen_renderer/source/render_graph.cpp`, `ngen_renderer/tests/render_graph_tests.cpp`, and the
[RHI](../../rhi.md) body's `DepthTarget`, `SwapChainDepth` and the `CommandList` state tracking.

**Touchpoints:**

| Path / symbol | Create / modify | Kind |
|---|---|---|
| ngen_renderer/include/ngen/renderer/render_graph.h `DepthWrite`, `PassDescription`, `CompiledPass` | modify | code |
| ngen_renderer/source/render_graph.cpp `validatePass`, `RenderGraph::compile`, `RenderGraph::execute` | modify | code |
| ngen_renderer/tests/render_graph_tests.cpp | modify | code |

**Fixed:** the names `DepthWrite`, `PassDescription::depth` and `CompiledPass::depthTarget`; the
barrier order colour, depth, reads; the check order above.
**Free:** how the depth store is found (a look-ahead over run order, or a second pass over the
compiled passes); a depth-renderable visitor beside the existing ones; the error wording; the
tests.
**Guardrails:** the depth load depends only on earlier passes in the frame: the first use always
clears, so a depth image imported in `DepthAttachment` still gets `Clear`. A pass without depth
leaves the depth target's tracking as it was, so a later depth pass still loads and gets its
`DepthAttachment` → `DepthAttachment` barrier.

**Done when:**
- *Agent-checkable:* every requirement and acceptance criterion in *Changes* is covered by a
  test · the Windows build and tests pass, existing ones each checking what it checked.
- *Human check:* none; the mesh example shows it at the milestone check.

**Delegation:** Sonnet implementer, full review. Barrier logic every pass relies on.
