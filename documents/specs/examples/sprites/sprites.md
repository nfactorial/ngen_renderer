# Sprites example — Spec

> - **Template:** v1 · **ID:** example-sprites
> - **Status:** built
> - **Blocked by:** [Example application](../example.md), [Renderer](../../graphics/renderer/renderer.md), [RHI](../../graphics/rhi/rhi.md)
> - **Background (not needed to build):** Feature: [Example application](../README.md) · Design: [renderer](../../../design/renderer.md) · Technical: none · Inputs: none

## Goal

`example_sprites` draws three textured sprites in the renderer's UI stage, showing layers, tint,
transparency and repeating texture coordinates. It is a `Scene` run by the
[Example application](../example.md)'s `run` with the default options.

## Scope

**In:** the two generated textures, their sampler and the three sprites.

**Out (non-goals):** loading any file: the textures are generated in code.

## Constraints and key decisions

- At start-up it creates two 8 × 8 `R8G8B8A8Unorm` textures,
  generated in code: a checkerboard of 1-pixel white and grey
  (128, 128, 128) squares, and vertical stripes alternating opaque red and transparent (alpha 0)
  columns, each 1 pixel wide. Both use one sampler with `Nearest` filters and `Repeat`
  addressing.
- Each frame it adds sprites in the stage `stage("UI")` returns, in this
  order: S1, stripes, layer 1, at (64, 64), 192 × 192, uv (0, 0, 2, 2); S2, checkerboard,
  layer 0, at (32, 32), 128 × 128; S3, checkerboard, layer 0, at (480, 32), 128 × 128, tint
  (1, 1, 1, 0.5). The renderer having no UI stage is a start-up failure.
- It is not built for Android.

## Modules and interfaces

### Sprites example  (graphics/examples/sprites/)

`example_sprites`: creates the two textures and the sampler and draws the three sprites.

**Acceptance:**
- Run normally and closed, it exits with status 0 and prints nothing to `stdout` or `stderr`.
