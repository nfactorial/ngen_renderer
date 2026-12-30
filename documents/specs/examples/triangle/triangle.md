# Triangle example — Spec

> - **Template:** v1 · **ID:** example-triangle
> - **Status:** built
> - **Blocked by:** [Example application](../example.md), [Renderer](../../graphics/renderer/renderer.md), [RHI](../../graphics/rhi/rhi.md)
> - **Background (not needed to build):** Feature: [Example application](../README.md) · Design: [renderer](../../../design/renderer.md) · Technical: none · Inputs: none

## Goal

`example_triangle` draws one vertex-coloured triangle through the renderer, with a pipeline and
shader of its own. It is a `Scene` run by the [Example application](../example.md)'s `run` with the
default options.

## Scope

**In:** the triangle's vertices, shader, pipeline and draw item.

**Out (non-goals):** a camera, materials or lighting.

## Constraints and key decisions

- The triangle's vertices are positions (`R32G32Float`, location 0) and colours
  (`R32G32B32Float`, location 1), interleaved and packed in binding 0 (position at offset 0,
  colour at offset 8, stride 20): (0, −0.5) red, (0.5, 0.5) green,
  (−0.5, 0.5) blue. Its shader is `graphics/examples/shaders/triangle.slang`, with entry points
  `vertexMain` and `fragmentMain`, compiled to `shaders/triangle.spv`; its pipeline declares
  `frameGroupLayout()` at `BindingSlot::Frame`, taken from the renderer when the triangle is created, and
  its vertex shader rotates its clip position by the frame's rotation. The pipeline culls nothing, so the
  winding has no effect.
- Each frame the list holds one draw item: the triangle's pipeline and vertex
  buffer at binding 0, 3 vertices, in the stage `stage("Opaque")` returns. The renderer clears
  to black and draws it over the whole window.

## Modules and interfaces

### Triangle example  (graphics/examples/triangle/)

`example_triangle`: loads the triangle's shader and draws the vertex-coloured triangle.

**Acceptance:**
- Started with the compiled shader missing, `example_triangle` prints an error naming
  `shaders/triangle.spv` and exits with status 1.
- Run normally and closed, it exits with status 0 and prints nothing to `stdout` or `stderr`.
- On Windows, `example_triangle`'s executable has the Windows GUI subsystem (`dumpbin /headers`
  reports `2 subsystem (Windows GUI)`).
