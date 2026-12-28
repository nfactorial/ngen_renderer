# Tone mapper — Spec

> - **Template:** v1 · **ID:** tone-mapper
> - **Status:** ready
> - **Blocked by:** [Renderer](renderer/renderer.md), [Frame constants](renderer/frame_constants/frame_constants.md), [RHI](rhi/rhi.md), [RHI descriptions](rhi/descriptions/descriptions.md)
> - **Background (not needed to build):** Feature: [Graphics](README.md) · Design: [renderer](../../design/renderer.md) · Technical: [renderer](../../technical/renderer.md) · Inputs: none

## Goal

`ToneMapper` turns a high-dynamic-range texture into colours a display can show, with a fitted ACES filmic curve.
It is optional: a game makes one, and adds the draw item it gives to a stage of its choice. A game that wants another
look draws a full-screen item of its own in its place.

## Scope

**In:** the class, its shader and its curve.

**Out (non-goals):**
- Exposure: the texture's values are taken as already exposed.
- Bloom, colour grading, a choice of curves, dithering, and output to high-dynamic-range displays.
- Making, resizing or keeping the textures it reads.

## Constraints and key decisions

- It is in namespace `ngen::renderer`, in the `ngen_renderer` target, and reaches the GPU only through `rhi::Device`.
- The renderer neither makes nor runs one: it is drawn only by the draw items a game adds.
- Its shader is `ngen_renderer/shaders/tone_mapper.slang`, with entry points `vertexMain` and `fragmentMain`, compiled and
  embedded in `ngen_renderer` as the sprite shader is, so it reads no file. It reads the vertex index as
  `SV_VulkanVertexID`.
- Its output is sRGB encoded in the shader, because its targets store the values as they are given.
- For each pixel, with c the sample's rgb:
  1. x = A × (c / 0.6), the division being there because the fit alone darkens mid-grey to about 0.6 of its value;
  2. y = (x × (x + 0.0245786) − 0.000090537) / (x × (0.983729 × x + 0.4329510) + 0.238081), for each component;
  3. the output is encode(saturate(B × y)), alpha 1.

  A and B multiply column vectors, their rows being:

  | A | B |
  |---|---|
  | 0.59719, 0.35458, 0.04823 | 1.60475, −0.53108, −0.07367 |
  | 0.07600, 0.90834, 0.01566 | −0.10208, 1.10813, −0.00605 |
  | 0.02840, 0.13383, 0.83777 | −0.00327, −0.07276, 1.07602 |

  `encode` is the sRGB encoding of each component: 12.92 × v up to 0.0031308, else 1.055 × v^(1/2.4) − 0.055.

## Modules and interfaces

### ToneMapper  (ngen_renderer/include/ngen/renderer/tone_mapper.h)

Owns the tone mapping shader, pipeline and sampler, and gives the draw items that use them.

**Interface:**
- `class ToneMapper`, movable and not copyable:
  - `static std::expected<ToneMapper, ngen::Error> create(rhi::Device &device, std::vector<rhi::PipelineTarget> targets = {rhi::SwapChainTarget{}})`:
    `targets` are those of every stage list its items are drawn in. It does not own the device, which must outlive it.
  - `std::expected<rhi::BindGroupHandle, ngen::Error> createGroup(rhi::TextureHandle source) const`: a group naming that
    texture and the sampler. The game owns it: it destroys it, and makes another when it remakes the texture.
  - `std::expected<DrawItem, ngen::Error> item(StageId stage, rhi::BindGroupHandle source, FrameConstants &constants, const std::array<float, 4> &area = {0, 0, 1, 1}) const`:
    the draw of the group's texture over `area` of the target: the x and y of its top-left corner, then its width and
    height, as fractions of the target's from its top left. `constants` is the renderer's `frameConstants()`, so an item
    lasts for one `render`.

**Requirements:**
- `create` returns `InvalidArgument` naming `targets` for a `TextureTarget` of `R8G8B8A8Srgb`, which would encode the output
  twice. Any other error is the device's. A failure leaves nothing it created live.
- The pipeline declares `Renderer::frameGroupLayout()` at `BindingSlot::Frame`, a `Material` group
  `{0: Sampler, 1: SampledTexture}` and 16 bytes of push constants, which hold `area`. It has no vertex buffer, blends
  nothing, culls nothing and uses no depth, so its items go in stages without depth.
- An item draws 4 vertices as a triangle strip covering `area`, with (u, v) (0, 0) at the area's top left and (1, 1) at its
  bottom right. The vertex shader applies the frame's rotation to the clip position, so `area` is in the window's own
  orientation.
- The sampler has `Linear` filters and `ClampToEdge` addressing.
- `item` allocates nothing on the heap unless it returns an error, which is `FrameConstants::add`'s.
- Destroying it destroys its shader, pipeline and sampler. A moved-from one owns nothing.

**Acceptance:**
- Drawn over a texture of one colour into a `UNORM` image, each within 2 of 255:

  | Texture | Output |
  |---|---|
  | (0, 0, 0) | (0, 0, 0) |
  | (0.18, 0.18, 0.18) | (0.499, 0.499, 0.499) |
  | (1, 1, 1) | (0.888, 0.888, 0.888) |
  | (1, 0.5, 0.25) | (0.901, 0.779, 0.638) |
  | (4, 0.5, 0.1) | (1, 0.838, 0.586) |
  | (100, 100, 100) | (1, 1, 1) |
- With `area` (0.5, 0, 0.5, 1), the right half of the image is drawn and the left half keeps its clear colour. A texture
  whose top-left texel alone is white shows it at the area's top left.
- On a `FakeDevice`, a frame of a main list with two items of two groups, of areas (0, 0, 0.5, 1) and (0.5, 0, 0.5, 1),
  binds the pipeline once and records two `draw(4)`, each after its own `Material` group and its area as push constants,
  with no `Warning` or `Error`.
- With `FrameConstants` that has under 16 bytes left, `item` returns `InvalidArgument`.
- For each creation, a device that fails it makes `create` return that error, with the live counts back to what they
  were once frames complete. Destroying a tone mapper, and a moved-to one, does the same.

## Build

**Milestone:** [Photometric lighting](../README.md)

**Read first:** `ngen_renderer/source/sprite_path.cpp` and `ngen_renderer/shaders/sprite.slang` (an embedded shader and its
pipeline), `ngen_renderer/CMakeLists.txt`, `example/post_effects/post_effects.cpp` and `example/shaders/post_effects.slang` (a
full-screen draw item), `example/tests/post_effects_shader_tests.cpp` (reading back a full-screen draw),
`ngen_renderer/tests/forwarding_device.h`.

**Touchpoints:**

| Path / symbol | Create / modify | Kind |
|---|---|---|
| `ngen_renderer/include/ngen/renderer/tone_mapper.h`, `ngen_renderer/source/tone_mapper.cpp` | create | code |
| `ngen_renderer/shaders/tone_mapper.slang` | create | code |
| `ngen_renderer/CMakeLists.txt` | modify | config |
| `ngen_renderer/tests/tone_mapper_tests.cpp`, `ngen_renderer/tests/vulkan_tone_mapper_tests.cpp` | create | code |
| `ngen_renderer/tests/CMakeLists.txt` | modify | config |
| `ngen_renderer/readme.md` | modify | code |

**Fixed:** the interface, the paths and the curve's constants. Each created file opens with
`// Spec: tone-mapper. Behaviour changes go through it.`
**Free:** how the class holds its handles, and whether the CMake rule that embeds a shader becomes a function that both
embedded shaders use.
**Guardrails:**
- Slang's `mul(M, v)` with a `float3x3` written row by row multiplies a column vector by the rows of the table.
- The tests that read an image back are labelled `gpu`.

**Done when:**
- *Agent-checkable:* every requirement and acceptance criterion above is covered by a test · CLAUDE.md's checks pass for the
  machine in use, existing tests each checking what they checked.
- *Human check:* none: nothing draws with it yet, and the milestone's photometric example shows it.

**Delegation:** Sonnet implementer, full review: a new public interface.
