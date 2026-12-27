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
