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
  - `void addPass(const PassDescription&)`: copies it into storage the graph keeps, so a caller can fill one
    `PassDescription` again for the next pass.
  - `std::expected<CompiledGraph, ngen::Error> compile() const`
  - `std::expected<void, ngen::Error> execute(rhi::CommandList&)`: compiles into storage the graph keeps, then, for
    each pass in order, records its barriers, `beginRendering(colorTarget, depth)`, `depth` pointing at the pass's
    depth target when it has one and `nullptr` otherwise, its `record`
    callback and `endRendering`. A pass with no `record` callback still records its barriers,
    `beginRendering` and `endRendering`. When compiling fails it records nothing, and its
    error is returned ahead of any other.
  - `void clear()`: removes every pass and resource, keeping their storage for the next frame, and releases the
    `record` callbacks.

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
- A `record` callback must not clear, fill or execute the graph that is running it.
- A moved-from graph is empty and can be filled again.
- Once frames have grown its storage, clearing the graph, filling it with as many imports and passes, their names, reads
  and barriers at most as long, and executing it allocates nothing in the graph, provided each `record` callback is one
  its `std::function` holds without allocating. Lengths are compared place by place: a pass's name and reads with those of
  the passes added at the same place before, its name and barriers with those of the passes that ran at the same place, so
  a longer one where none as long has been allocates once. What the `CommandList` allocates to record the commands, as its
  check of a barrier on a texture can, is not the graph's.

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
- A graph executed, cleared, then filled with fewer passes that have other names, no depth, no reads and no `record`,
  compiles to those passes alone, with nothing left of the first frame's.

## Pending changes

### Separate barrier target spelling  (in [RHI barriers](../../rhi/barriers/barriers.md))

### Fixed graph storage  [ready]

**Blocked by:** [Render graph](render_graph.md), [Renderer](../renderer.md), [RHI barriers](../../rhi/barriers/barriers.md) › `Separate barrier target spelling`
**Milestone:** [Zero-allocation frames](../../../README.md)

**Brief:** A graph is made with limits on what one frame's graph may hold, allocates storage for that once, and never grows
it. A frame that needs more fails to compile, with an error naming the amount and the limit.

**Changes:** (the texts replaced are as `Separate barrier target spelling` leaves them)
- **Replace** (Constraints and key decisions): "A graph describes one frame. It is filled, compiled or executed, then
  cleared for the next frame." with "A graph describes one frame. It is filled, compiled or executed, then cleared for the
  next frame. Its storage is a fixed size, given when it is made: it is never exceeded and never grows."
- **Add** (RenderGraph, Interface): `struct GraphLimits { size_t passes = 128; size_t imports = 128; size_t reads = 256; size_t nameBytes = 4096; }`,
  comparable with `==`: the most one frame's graph holds: its passes, its imported resources and, over all its passes
  together, their reads and the characters of their names.
- **Add** (RenderGraph, Interface, first of `class RenderGraph`): `explicit RenderGraph(const GraphLimits& = {})`: allocates
  the storage for that much. A graph is movable and not copyable.
- **Replace** (RenderGraph, Interface): "`ResourceId importTarget(rhi::BarrierTarget, rhi::ResourceState current)`" with
  "`ResourceId importTarget(rhi::BarrierTarget, rhi::ResourceState current)`: an import past the limit is left out, and
  gets an id no graph issues (`UINT32_MAX`)."
- **Replace** (RenderGraph, Interface): "copies it into storage the graph keeps, so a caller can fill one
  `PassDescription` again for the next pass." with "copies it into the graph's storage, so a caller can fill one
  `PassDescription` again for the next pass. A pass that takes any of the limits past its amount is left out whole."
- **Replace** (RenderGraph, Interface): "compiles into storage the graph keeps, then," with "compiles in the graph's own
  storage, then,"
- **Replace** (RenderGraph, Interface): "removes every pass and resource, keeping their storage for the next frame, and
  releases the `record` callbacks." with "removes every pass and resource, and releases the `record` callbacks."
- **Add** (RenderGraph, Requirements): `compile` returns `InvalidArgument` when the graph was given more than a limit since
  it was made or last cleared, what was left out included:
  `compile: the graph was given <n> <what>, above its limit of <m>`, `<what>` being `passes`, `imports`, `reads` or
  `bytes of pass names`, checked in that order and before anything else. `execute` then records nothing, as for any
  compile error.
- **Replace** (RenderGraph, Requirements): "A moved-from graph is empty and can be filled again." with "A moved-from graph
  is empty and has limits of 0."
- **Replace** (RenderGraph, Requirements): the item from "Once frames have grown its storage, clearing the graph," to "is
  not the graph's." with "Only making a graph, `compile` and a call that returns an error allocate, whatever each frame
  holds, provided each `record` callback is one its `std::function` holds without allocating. What the `CommandList`
  allocates to record the commands is not the graph's."
- **Add** (RenderGraph, Acceptance): With limits of 2 passes, 2 imports, 1 read and 8 name bytes, each of these makes
  `compile` return `InvalidArgument` naming both numbers: a third pass (3 and 2); a third import (3 and 2); a second read
  (2 and 1); passes named "abcde" and "fghi" (9 and 8). `execute` onto a `FakeDevice` frame of each records no command.
  After `clear`, two passes and two imports that use every limit exactly compile.
- **Add** (RenderGraph, Acceptance): Onto a `CommandList` that allocates nothing, filling and executing a graph's first
  frame, clearing it, then filling and executing a frame of fewer passes, one with a longer name and more reads than any
  before, allocates nothing.
- **Add** (Renderer › Renderer, Interface, the steps `render` runs): `GraphLimits graphLimits(const RendererConfiguration&)`:
  what the graph of any frame within the configuration's budget needs. With L `budget.renderLists` and S the number of
  stages of the longest stage list: L × S passes, 2 × L imports, S × L × (L − 1) / 2 reads, and L × S times the longest
  name a pass can have, which is `action <L − 1>: ` then the longer of `Clear` and the longest stage name.
- **Add** (Renderer › Renderer, Acceptance, the steps alone): With a budget of 3 lists and the default stages in the main
  list and one texture list, `graphLimits` is 15 passes, 6 imports, 15 reads and 315 name bytes (15 of
  `action 2: Transparent`'s 21). With a budget of 30 lists and depth in every stage, 29 actions, each on textures of its
  own, and a main list, all drawing in every stage, give through `buildFrameGraph` a graph that compiles to 150 passes: it
  has 60 imports and 2175 reads, all that its limits allow.

**Read first:** `ngen_renderer/include/ngen/renderer/render_graph.h`, `ngen_renderer/source/render_graph.cpp`,
`ngen_renderer/source/frame_steps.cpp` (`buildFrameGraph`).

**Touchpoints:**

| Path / symbol | Create / modify | Kind |
|---|---|---|
| `ngen_renderer/include/ngen/renderer/render_graph.h`, `ngen_renderer/source/render_graph.cpp` | modify | code |
| `ngen_renderer/source/frame_steps.h`, `ngen_renderer/source/frame_steps.cpp` `graphLimits`, `buildFrameGraph` | modify | code |
| `ngen_renderer/tests/render_graph_tests.cpp`, `ngen_renderer/tests/renderer_frame_steps_tests.cpp`, `ngen_renderer/tests/CMakeLists.txt` | modify | code |

**Fixed:** `PassDescription`, `CompiledPass` and `CompiledGraph`, and every existing message. `buildFrameGraph` makes its
graph with `graphLimits` of its configuration.
**Free:** how the storage is laid out, and the tests, which count with `ngen_allocation_counter`
(`ngen_rhi/tests/allocation_counter.h`).
**Guardrails:**
- Reads and names are limited over the whole frame, so each is one block that passes take consecutive parts of. Storage
  of its own for each pass would have to grow, or be as large for every pass as for the largest.
- A frame's barriers need no limit of their own: they are at most 4 × passes + imports, because a read adds one only to a
  resource that was imported or written since it was last read.
- The amounts given are counted in full even once something is left out, so the error names what the frame needs.
- The counting test holds in MSVC's Debug build too, where making any container or `std::string` allocates: filling and
  executing make none.

**Done when:**
- *Agent-checkable:* every requirement and acceptance criterion in Changes is covered by a test · the allocation test
  passes at its present limits · tests, build and the Android APK pass, existing tests each checking what it checked, but
  for the one of a moved-from graph, which checks the new text
- *Human check:* run `example_post_effects`: it looks as it did.

**Delegation:** deep implementer, full review. The graph's storage is rewritten under every frame's barriers.
