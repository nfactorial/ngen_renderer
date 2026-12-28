# RHI barriers — Spec

> - **Template:** v1 · **ID:** rhi-barriers
> - **Status:** built
> - **Blocked by:** [RHI handles](../handles/handles.md), [Platform](../../../platform/platform.md)
> - **Background (not needed to build):** Feature: [RHI](../README.md) · Design: [renderer](../../../../design/renderer.md) · Technical: [renderer](../../../../technical/renderer.md) · Inputs: none

## Goal

The barrier model: the states a resource moves between, the targets a barrier applies to, the
barrier value itself, and the rules every barrier must keep, checked by one shared `validate`.

## Scope

**In:**
- `ResourceState`, the barrier targets and `BarrierTarget`, `Barrier`.
- `BarrierTargetTraits` and `barrierTargetTraits`.
- `validate(Barrier, trackedState)`.

**Out (non-goals):**
- Tracking a target's state across a frame, and recording barriers on a GPU.
- Targets other than the swap chain image, its depth image, render target textures and the test-only image.

## Constraints and key decisions

- The types are in `ngen_rhi`'s `descriptions.h`, under namespace `ngen::rhi`.
- `validate` returns `std::expected<void, ngen::Error>` and is `[[nodiscard]]`; a broken rule is
  `InvalidArgument`.

## Modules and interfaces

### Barriers  (ngen_rhi/include/ngen/rhi/descriptions.h)

What a barrier is and the rules it keeps, independent of how a backend records it.

**Interface:**
- `enum class ResourceState { Undefined, ColorAttachment, DepthAttachment, ShaderRead, Present }`: how a
  resource is used. `Undefined` means its contents may be discarded.
- `struct SwapChainImage {}`: names this frame's swap chain image, together with the multisampled
  image passes render to when the device's sample count is above 1, comparable with `==`.
- `struct SwapChainDepth {}`: names the swap chain's depth image, comparable with `==`.
- `struct TestImage { uint32_t id = 0; }`: a test-only target, comparable with `==`, for code that
  only computes barriers. Shaders may read it.
- `using BarrierTarget = std::variant<SwapChainImage, SwapChainDepth, TextureHandle, TestImage>`: what a
  barrier applies to. A `TextureHandle` names a render target texture, with its multisampled image when
  it has one.
- `struct Barrier { BarrierTarget target; ResourceState before = ResourceState::Undefined; ResourceState after = ResourceState::Undefined; }`,
  comparable with `==`.
- `std::expected<void, ngen::Error> validate(const Barrier&, ResourceState trackedState)`: the
  barrier rules below, for every backend to share.
- `struct BarrierTargetTraits { const char *name; std::string spelling; bool shaderReadable; bool deviceImage; bool colorRenderable; bool depthRenderable; bool presentable; }`
  and `BarrierTargetTraits barrierTargetTraits(const BarrierTarget&)`: what holds for a target: what a
  message calls it, how its value is spelled, whether shaders may read it, whether a device has an image
  behind it, whether a pass may render to it as colour and as depth, and whether it is presented.

**Requirements:**
- What is true of every target of a kind is asked of `barrierTargetTraits`. Any other visit only finds
  what its own place holds for the target (a tracked state, an image). Each uses `std::visit` with one
  case per alternative, so a target added later fails to compile wherever it is unhandled.
- The traits of each target:

  | Target | `name` | `spelling` | Shader readable | Device image | Colour | Depth | Presented |
  |---|---|---|---|---|---|---|---|
  | `SwapChainImage` | the swap chain image | `SwapChainImage` | no | yes | yes | no | yes |
  | `SwapChainDepth` | the swap chain's depth image | `SwapChainDepth` | no | yes | no | yes | no |
  | `TextureHandle` | a render target texture | `Texture{<index>, <generation>}` | yes | yes | yes | yes | no |
  | `TestImage` | a TestImage | `TestImage{<id>}` | yes | no | yes | yes | yes |

- Traits hold for every render target texture. That a colour one never takes `DepthAttachment`, nor a
  `Depth` one `ColorAttachment`, is checked by the command state, which knows the texture's description.
- A barrier breaking several rules gets one error, checked in order: a state the target never
  takes (`ColorAttachment`, `DepthAttachment`, `ShaderRead` or `Present` where its traits say it is
  not colour renderable, depth renderable, shader readable or presented), `after` of `Undefined`,
  then `before` not matching `trackedState`.
- `validate` applies its `after` and `before` rules to a `TestImage` as to any target, and
  accepts every state on it.

## Pending changes

### Separate barrier target spelling  [ready]

**Blocked by:** [RHI barriers](barriers.md), [Render graph](../../renderer/render_graph/render_graph.md), [RHI command state](../../rhi_command_state.md)
**Milestone:** [Zero-allocation frames](../../../README.md)

**Brief:** How a target's value is spelled leaves `BarrierTargetTraits` for a function of its own, called only when a
message needs it, so asking for a target's traits and checking a barrier allocate nothing.

**Changes:**
- **Replace** (Scope, In): "`BarrierTargetTraits` and `barrierTargetTraits`." with "`BarrierTargetTraits`,
  `barrierTargetTraits` and `barrierTargetSpelling`."
- **Replace** (Barriers, Interface): "`struct BarrierTargetTraits { const char *name; std::string spelling; bool shaderReadable; bool deviceImage; bool colorRenderable; bool depthRenderable; bool presentable; }`"
  with "`struct BarrierTargetTraits { const char *name; bool shaderReadable; bool deviceImage; bool colorRenderable; bool depthRenderable; bool presentable; }`",
  and in the same item remove "how its value is spelled,".
- **Add** (Barriers, Interface): `std::string barrierTargetSpelling(const BarrierTarget&)`: how a target's value is spelled
  in a message, as the table gives it. It is `[[nodiscard]]`.
- **Replace** (Barriers, Requirements): "What is true of every target of a kind is asked of `barrierTargetTraits`." with
  "What is true of every target of a kind is asked of `barrierTargetTraits`, and how one is spelled of
  `barrierTargetSpelling`."
- **Replace** (Barriers, Requirements): "The traits of each target:" with "The traits and the spelling of each target:"
- **Add** (Barriers, Requirements): `barrierTargetTraits`, and a `validate` of a barrier that succeeds, allocate nothing,
  whatever the target.
- **Add** (Barriers, a new **Acceptance**): With t the `TextureHandle` of index and generation 4294967295,
  `barrierTargetTraits(t)` and a `validate` that accepts `{t, ShaderRead, ColorAttachment}` allocate nothing, and
  `barrierTargetSpelling(t)` is `Texture{4294967295, 4294967295}`.
- **Replace** (Render graph › RenderGraph, Requirements): "with `<target>` its traits' `spelling`" with "with `<target>`
  its `barrierTargetSpelling`"
- **Replace** (Render graph › RenderGraph, Requirements): "What the `CommandList` allocates to record the commands, as its
  check of a barrier on a texture can, is not the graph's." with "What the `CommandList` allocates to record the commands
  is not the graph's."
- **Replace** (RHI command state › Command state, Requirements): "unless a command is refused or `endFrame` gives an
  `openPass`, and with one exception: `barrier` on a texture builds the texture's spelling (in `validate(Barrier)`), which
  allocates once it outgrows the string's own storage, with MSVC when the handle's index and generation have more than 4
  digits between them." with "unless a command is refused or `endFrame` gives an `openPass`."

**Read first:** `ngen_rhi/source/descriptions.cpp` (`alternativeTraits`), `ngen_renderer/source/render_graph.cpp`
(`kindTraits` and its callers).

**Touchpoints:**

| Path / symbol | Create / modify | Kind |
|---|---|---|
| `ngen_rhi/include/ngen/rhi/descriptions.h` `BarrierTargetTraits`, `barrierTargetSpelling` | modify | code |
| `ngen_rhi/source/descriptions.cpp` | modify | code |
| `ngen_renderer/source/render_graph.cpp` | modify | code |
| `ngen_rhi/tests/allocation_counter.h`, `ngen_rhi/tests/allocation_counter.cpp` | create | code |
| `ngen_rhi/tests/descriptions_tests.cpp`, `ngen_rhi/tests/CMakeLists.txt` | modify | code |

**Fixed:**
- Every message and spelling. `kindTraits` goes: the graph asks `barrierTargetTraits` directly.
- The allocation counter is a CMake target of its own, `ngen_allocation_counter`, that a test program links. It replaces the
  global `operator new` and `operator delete`, aligned forms included, and counts only on a thread, and only while, a test
  has counting on. It includes nothing of ngen, and builds with every toolchain. Its files start with
  `// Spec: rhi-barriers. Behaviour changes go through it.`
**Free:** the counter's interface, and the tests.
**Guardrails:**
- `barrierTargetSpelling` visits with one overload per alternative, as the traits do, so a target added later fails to
  compile there.
- A test that expects no allocations first shows that the counter counts one.
- `example_allocation_tests` keeps its own counter, which records where each allocation was made.

**Done when:**
- *Agent-checkable:* every acceptance criterion in Changes is covered by a test, in Debug too · `kindTraits` and
  `.spelling` are in no source file · tests, build and the Android APK pass, existing tests each checking what it checked
- *Human check:* none beyond the test run: no message or picture changes.

**Delegation:** Sonnet implementer, full review. Small, but a public type of the RHI.
