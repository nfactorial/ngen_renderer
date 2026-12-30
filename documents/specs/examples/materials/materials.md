# Materials example — Spec

> - **Template:** v1 · **ID:** example-materials
> - **Status:** built
> - **Blocked by:** [Example application](../example.md), [Renderer](../../graphics/renderer/renderer.md), [Materials](../../graphics/renderer/material/material.md), [Material build](../../graphics/renderer/material_build/material_build.md), [Material store](../../graphics/renderer/material_store/material_store.md), [Forward lighting](../../graphics/renderer/lighting/lighting.md), [RHI](../../graphics/rhi/rhi.md)
> - **Background (not needed to build):** Feature: [Example application](../README.md) · Design: [renderer](../../../design/renderer.md) · Technical: none · Inputs: none

## Goal

`example_materials` draws eight tiles in front of a checkered wall, one for each material setting to
compare: each blend mode, alpha to coverage, and culling. It also shows the saved pipeline cache. It
is a `Scene` run by the [Example application](../example.md)'s `run`.

## Scope

**In:** the tiles, the wall, their one material source, the camera and the light, and the example's
`--verbose` argument.

**Out (non-goals):** textures; every pattern is computed in the material.

## Constraints and key decisions

- It is not built for Android.
- `example_materials_tests` tests the scene on the fake device, the pipeline cache file and the messages, and,
  labelled `gpu`, its material's output, made by a `MaterialStore`.

## Modules and interfaces

### Materials example  (graphics/examples/materials/)

`example_materials`: eight tiles in front of a checkered wall, one for each material setting to compare,
drawn from one quad and one SPIR-V.

**Requirements:**
- It runs with 4 samples per pixel, `pipelineCacheFile` `materials_pipelines.bin`, `defaultStages()` with
  Opaque's and Transparent's `depth` set, and `verbose` exactly when its one argument is `--verbose`; any
  other arguments are ignored.
- The material is `graphics/examples/materials/tile_material.slang`, for the Standard model, built to
  `shaders/tile.spv`.
  Its block is `TileParameters { float4 albedoAlpha; float4 roughnessMetalness; float4 pattern; }`, 48
  bytes, matched by a C++ struct checked against its layout header with `NGEN_CHECK_MATERIAL_SIZE` and,
  for each field, `NGEN_CHECK_MATERIAL_FIELD`. With r the distance of `uv0` from (0.5, 0.5): alpha is
  `albedoAlpha.a`, times `0.5 + 0.5 × cos(2π × pattern.x × r)` when `pattern.x` is above 0; albedo is
  `albedoAlpha.rgb`, and when `pattern.y` is above 0, times 0.25 on the squares of a `pattern.y` ×
  `pattern.y` checkerboard over `uv0` whose column plus row is odd. The normal is flat, with no emissive.
- Every tile is a unit quad in the XY plane facing +Z (tangent +X), in the materials' vertex layout with 6
  `Uint16` indices, `uv0` (0, 0) at its bottom-left and v running up, drawn with a uniform scale of 1.1.
  The camera, set on the Opaque and Transparent stages, looks down −Z from (0, 0, 4) with the shared
  projection, `makeProjection`. Columns are at x = −2.1, −0.7, 0.7 and 2.1, and rows
  at y = 0.75 and −0.75, at z = 0.
- The wall is the same quad scaled to 7.2 × 5.4 at z = −0.5: `Opaque`, albedo (0.7, 0.7, 0.7), alpha 1,
  `pattern.y` 18.
- The tiles, left to right, top row first. Those marked T are in the Transparent stage, the rest in Opaque:

  | Tile | Blend and state | Albedo, alpha | `pattern.x` | Turns |
  |---|---|---|---|---|
  | 1 | `Masked` | (0.2, 0.7, 0.3), 1 | 6 | about Z |
  | 2 | `Masked`, `alphaToCoverage` | (0.2, 0.7, 0.3), 1 | 6 | about Z |
  | 3 | `Opaque` | (0.2, 0.4, 0.9), 0.4 | 0 | no |
  | 4 T | `Premultiplied` | (0.2, 0.4, 0.9), 0.4 | 0 | no |
  | 5 T | `Additive` | (0.5, 0.2, 0.1), 1 | 0 | no |
  | 6 T | `Multiply` | (1, 0.5, 0.2), 1 | 0 | no |
  | 7 | `Opaque`, `CullMode::None` | (0.9, 0.6, 0.1), 1 | 0 | about Y |
  | 8 | `Opaque`, `CullMode::Back` | (0.9, 0.6, 0.1), 1 | 0 | about Y |

- A turning tile turns counter-clockwise, seen from the axis's positive end, at its *Tunables* speed, by
  the seconds since the scene's `create`, read when the frame is drawn.
- Every tile has the *Tunables*' tile roughness and metalness 0, and the wall roughness 1 and metalness 0.
  The list's ambient colour is (0.3, 0.3, 0.3), and one white directional light of direction
  (−0.3, −0.5, −1) and the *Tunables*' tile light intensity lights everything.

**Acceptance:**
- Started with the compiled material missing, `example_materials` prints an error naming `shaders/tile.spv`
  and exits with status 1, printing nothing to `stdout`.
- Run normally and closed, it exits with status 0 and prints nothing to `stdout` or `stderr`.
- Run and closed twice with `--verbose`, the second run prints
  `info: pipeline cache: starting from <n> bytes`, `<n>` being the size of `materials_pipelines.bin`.

## Tunables

| Knob | Range | Default | Final |
|---|---|---|---|
| Tile turn about Z (tiles 1, 2) | 0 – 1 rad/s | 0.1 | 0.1 |
| Tile turn about Y (tiles 7, 8) | 0 – 3 rad/s | 0.8 | 0.8 |
| Tile roughness | 0 – 1 | 0.3 | 0.3 |
| Tile light intensity | 0 – 10 | 2.5 | 2.5 |
