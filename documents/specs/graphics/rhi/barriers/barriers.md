# RHI barriers — Spec

> - **Template:** v1 · **ID:** rhi-barriers
> - **Status:** built
> - **Blocked by:** [Platform](../../../platform/platform.md)
> - **Background (not needed to build):** Feature: [RHI](../README.md) · Design: [renderer](../../../../design/renderer.md) · Technical: [renderer](../../../../technical/renderer.md) · Inputs: none

## Goal

The barrier model: the states a resource moves between, the targets a barrier applies to, the
barrier value itself, and the rules every barrier must keep, checked by one shared `validate`.

## Scope

**In:**
- `ResourceState`, the barrier targets and `BarrierTarget`, `Barrier`.
- `validate(Barrier, trackedState)`.

**Out (non-goals):**
- Tracking a target's state across a frame, and recording barriers on a GPU.
- Targets other than the swap chain image, its depth image and the test-only image.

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
- `using BarrierTarget = std::variant<SwapChainImage, SwapChainDepth, TestImage>`: what a barrier applies to.
- `struct Barrier { BarrierTarget target; ResourceState before = ResourceState::Undefined; ResourceState after = ResourceState::Undefined; }`,
  comparable with `==`.
- `std::expected<void, ngen::Error> validate(const Barrier&, ResourceState trackedState)`: the
  barrier rules below, for every backend to share.

**Requirements:**
- Every place that visits a `BarrierTarget` uses `std::visit` with one case per alternative, so a
  target added later fails to compile wherever it is unhandled.
- A barrier breaking several rules gets one error, checked in order: a state the target never
  takes (`ShaderRead` or `DepthAttachment` on the swap chain image; `ColorAttachment`,
  `ShaderRead` or `Present` on the depth image), `after` of `Undefined`, then `before` not
  matching `trackedState`.
- `validate` applies its `after` and `before` rules to a `TestImage` as to any target, and
  accepts every state on it.

## Pending changes

### Barrier target traits  [ready]

**Blocked by:** [Render graph](../../renderer/render_graph/render_graph.md)
**Milestone:** [Render to texture](../../../README.md)

**Brief:** What is true of each kind of barrier target is said once, beside `BarrierTarget`, in place of the per-alternative overloads the
RHI and the render graph each keep. A target added later then has one description to write. The render graph's two messages that assume
which target failed name the target that did.

**Changes:**
- **Add** (Barriers, Interface): "- `struct BarrierTargetTraits { const char *name; std::string spelling; bool shaderReadable; bool deviceImage; bool colorRenderable; bool depthRenderable; bool presentable; }`
  and `BarrierTargetTraits barrierTargetTraits(const BarrierTarget&)`: what holds for a target: what a message calls it, how its value is
  spelled, whether shaders may read it, whether a device has an image behind it, whether a pass may render to it as colour and as depth, and
  whether it is presented."
- **Add** (Barriers, Requirements):

  "- The traits of each target:

    | Target | `name` | `spelling` | Shader readable | Device image | Colour | Depth | Presented |
    |---|---|---|---|---|---|---|---|
    | `SwapChainImage` | the swap chain image | `SwapChainImage` | no | yes | yes | no | yes |
    | `SwapChainDepth` | the swap chain's depth image | `SwapChainDepth` | no | yes | no | yes | no |
    | `TestImage` | a TestImage | `TestImage{<id>}` | yes | no | yes | yes | yes |"
- **Replace** (Barriers, Requirements): "Every place that visits a `BarrierTarget` uses `std::visit` with one case per alternative, so a
  target added later fails to compile wherever it is unhandled." with "What is true of every target of a kind is asked of
  `barrierTargetTraits`. Any other visit only finds what its own place holds for the target (a tracked state, an image). Each uses
  `std::visit` with one case per alternative, so a target added later fails to compile wherever it is unhandled."
- **Replace** (Barriers, Requirements): "a state the target never takes (`ShaderRead` or `DepthAttachment` on the swap chain image;
  `ColorAttachment`, `ShaderRead` or `Present` on the depth image)," with "a state the target never takes (`ColorAttachment`,
  `DepthAttachment`, `ShaderRead` or `Present` where its traits say it is not colour renderable, depth renderable, shader readable or
  presented),".
- **Replace** (render-graph › RenderGraph, Requirements): "the message naming which of the two it reads; or a pass's colour target is the
  depth image, because it cannot be rendered to as colour," with "the message naming which of the two it reads; or a pass's colour target
  cannot be rendered to as colour, the message naming the target,".
- **Replace** (render-graph › RenderGraph, Requirements): "it is the swap chain image, because that cannot be rendered to as depth;" with "it
  cannot be rendered to as depth, the message naming the target;".
- **Replace** (render-graph › RenderGraph, Requirements): "with `<target>` spelled `SwapChainImage`, `SwapChainDepth` or `TestImage{<id>}`."
  with "with `<target>` its traits' `spelling`."
- **Add** (render-graph › RenderGraph, Requirements): "- What the graph needs to know of a target (what it is called, whether it can be read,
  rendered to or executed on) comes from the [RHI barriers](../../rhi/barriers/barriers.md) spec's `barrierTargetTraits`."
- **Replace** (render-graph › header, *Blocked by*): "[RHI](../../rhi/rhi.md)" with "[RHI](../../rhi/rhi.md), [RHI
  barriers](../../rhi/barriers/barriers.md)".

**Read first:** `ngen_rhi/source/descriptions.cpp` (`alternativeName`, `alternativeTakes`, `validate(Barrier, …)`),
`ngen_renderer/source/render_graph.cpp`, `ngen_rhi/source/command_state.cpp` (`state`, `trackedAlternative`).

**Touchpoints:**

| Path / symbol | Create / modify | Kind |
|---|---|---|
| `ngen_rhi/include/ngen/rhi/descriptions.h` `BarrierTargetTraits` | modify | code |
| `ngen_rhi/source/descriptions.cpp` | modify | code |
| `ngen_renderer/source/render_graph.cpp` | modify | code |

**Fixed:** the names above. Which barriers and graphs are accepted, and the order of every check, stay as they are.
**Free:** the order of the checks' code, and how the traits are built.
**Guardrails:**
- `CommandState::state` and the Vulkan command list keep their own visits: they find a tracked state and an image, which are no trait.

**Done when:**
- *Agent-checkable:* each row of the traits table is covered by a test · a pass with the depth image as colour target, and one with the
  swap chain image as depth target, each fail to compile with a message holding that target's `name` · `render_graph.cpp` holds no
  `std::visit` · CLAUDE.md's checks pass for the machine in use, existing tests each checking what they checked.
- *Human check:* none: only the wording of error messages changes, `validate(Barrier)`'s for the depth image among them. The tests prove it.

**Delegation:** Sonnet implementer, full review: shared code every barrier goes through.

### Rendering to textures  (in [RHI](../rhi.md))
