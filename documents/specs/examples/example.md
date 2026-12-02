# Example application — Spec

> - **Template:** v1 · **ID:** example
> - **Status:** built
> - **Blocked by:** [Renderer](../graphics/renderer/renderer.md), [RHI Vulkan backend](../graphics/rhi_vulkan.md), [RHI](../graphics/rhi.md), [Platform](../platform/platform.md)
> - **Background (not needed to build):** Feature: [ngen](../README.md) · Design: [renderer](../../design/renderer.md) · Technical: none · Inputs: none

## Goal

The example application is ngen's visual check: a window that draws a vertex-coloured
triangle through ngen, and keeps drawing it as the window is resized, minimised and restored.
It is a composition root: it creates the SDL window, the Vulkan device and the renderer, and
ties them together. Its code is `example/`: `main.cpp` holds start-up, the frame loop and shutdown, and
`render.cpp` the shader loading and the triangle's resources.

## Scope

**In:**
- The window, device, triangle resources and frame loop of the example.
- Forwarding the window's events to the device.

**Out (non-goals):**
- Input beyond closing the window.
- Any rendering feature beyond the triangle.

## Constraints and key decisions

- The example uses `ngen::platform::SdlWindow`, `ngen::rhi::vulkan::VulkanDevice` with
  validation on, and `ngen::renderer::Renderer` with the default configuration. It creates its
  resources through `ngen::rhi::Device` and draws only through `Renderer::render`.
- The window is 640 × 480, resizable, titled "nGen - Vulkan Test".
- The triangle's vertices are positions (`R32G32Float`, location 0) and colours
  (`R32G32B32Float`, location 1), interleaved and packed in binding 0 (position at offset 0,
  colour at offset 8, stride 20): (0, −0.5) red, (0.5, 0.5) green,
  (−0.5, 0.5) blue. Its shader is `example/shaders/triangle.slang`, with entry points
  `vertexMain` and `fragmentMain`, compiled to `shaders/triangle.spv` beside the executable as
  the build does today. The pipeline culls nothing, so the winding has no effect.
- Each frame submits a render list holding one draw item: the triangle's pipeline and vertex
  buffer at binding 0, 3 vertices, in the stage `stage("Opaque")` returns. The renderer clears
  to black and draws it over the whole window.
- The compiled shader is read before SDL is started, so a missing shader is reported before
  anything else is created.
- The example prints nothing when all is well, and exits with status 0 when the window is
  closed. Any failure, at start-up or after it (starting SDL, fetching the window's handles,
  creating the renderer, the renderer having no Opaque stage, `onResumed` or `render`
  returning an error), is printed once to `stderr`; the example then
  shuts down as the guardrails order and exits with status 1. `render` returning `Skipped` is not a failure.
- The frame loop passes every SDL event, polled or returned by `SDL_WaitEventTimeout`, to
  `SdlWindow::handleEvent`, then drains the window's `pollEvents` and forwards its `Resized`,
  `Suspended` and `Resumed` events to the device, and stops on `CloseRequested`, drawing no further frame. On `Resumed` it
  fetches fresh handles with `nativeWindow()` before calling `onResumed`, because handles from
  before a suspension are invalid.
  While `render` returns `Skipped`, it waits for events (`SDL_WaitEventTimeout`, 100 ms)
  instead of spinning.
- Beyond the ngen modules, the example links SDL3 only.
- Shutdown runs in reverse order of creation: every handle the example creates, and the
  renderer, are destroyed before the device, the device before the window, and the window before `SDL_Quit`.

## Modules and interfaces

### Example  (example/main.cpp, example/render.cpp)

Starts SDL, creates the window, device and renderer, loads the triangle, runs the frame loop,
and shuts down in reverse order.

**Acceptance:**
- Started with the compiled shader missing, the example prints an error naming
  `shaders/triangle.spv` and exits with status 1.
- Run normally and closed, it exits with status 0 and prints nothing to `stdout` or `stderr`.

## Pending changes

### Sprites in the example  [ready]

**Blocked by:** [Renderer](../graphics/renderer/renderer.md) › `Sprite path`
**Milestone:** [Sprites](../README.md)

**Brief:** The example also draws textured sprites in layered order, batched, alongside the
triangle. Its textures are generated in code, so it loads no image file.

**Changes:**
- **Replace** (Goal): "a window that draws a vertex-coloured triangle through ngen" → "a window
  that draws a vertex-coloured triangle and textured sprites through ngen"
- **Replace** (Scope › Out): "Any rendering feature beyond the triangle." → "Any rendering
  feature beyond the triangle and the sprites. Loading images from files."
- **Add** (Constraints):
  - At start-up, after the triangle, the example creates two 8 × 8 `R8G8B8A8Unorm` textures,
    generated in code: a checkerboard of 1-pixel white and grey (128, 128, 128) squares, and
    vertical stripes alternating opaque red and transparent (alpha 0) columns, each 1 pixel
    wide. Both use one sampler with `Nearest` filters and `Repeat` addressing.
  - Each frame adds, after the triangle, sprites in the stage `stage("UI")` returns, in this
    order: S1, stripes, layer 1, at (64, 64), 192 × 192, uv (0, 0, 2, 2); S2, checkerboard,
    layer 0, at (32, 32), 128 × 128; S3, checkerboard, layer 0, at (480, 32), 128 × 128, tint
    (1, 1, 1, 0.5). The renderer having no UI stage is a start-up failure like a missing Opaque
    stage.
  - Shutdown destroys the textures and sampler with the triangle's resources, before the
    device.

**Read first:** [Example application](example.md); `example/render.cpp`, `example/main.cpp`.

**Touchpoints:**

| Path / symbol | Create / modify | Kind |
|---|---|---|
| example/render.h, render.cpp, main.cpp | modify | code |

**Free:** whether the sprites live beside `Triangle` or in a class of their own.

**Done when:**
- *Agent-checkable:* the build and the example's existing test pass.
- *Human check:* run the example. Over the black background: the two grey-and-white
  checkerboards at the top left and top right, the right one half-transparent; red stripes over
  the left checkerboard, with the checkerboard showing between them; the triangle under the
  sprites where they overlap. Resizing keeps the sprites the same size in pixels. No validation
  message is printed.

**Delegation:** Sonnet implementer, light review. Composition-root code only.
