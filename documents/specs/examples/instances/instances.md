# Instances example — Spec

> - **Template:** v1 · **ID:** example-instances
> - **Status:** built
> - **Blocked by:** [Example application](../example.md), [Renderer](../../graphics/renderer/renderer.md), [Materials](../../graphics/renderer/material/material.md), [Material build](../../graphics/renderer/material_build/material_build.md), [Material store](../../graphics/renderer/material_store/material_store.md), [Forward lighting](../../graphics/renderer/lighting/lighting.md), [RHI](../../graphics/rhi/rhi.md)
> - **Background (not needed to build):** Feature: [Example application](../README.md) · Design: [renderer](../../../design/renderer.md) · Technical: none · Inputs: none

## Goal

`example_instances` draws a grid of 96 turning cubes that are instances of one material, each with its
own colour, roughness and texture, sharing one shader and pipeline. It is a `Scene` run by the
[Example application](../example.md)'s `run`.

## Scope

**In:** the cubes' material and its instances, their textures and sampler, the grid, the camera and the light.

**Out (non-goals):** hardware instancing: each cube is a mesh item of its own.

## Constraints and key decisions

- It is not built for Android.
- `example_instances_tests` tests the scene on the fake device and, labelled `gpu`, its material's output.

## Modules and interfaces

### Instances example  (graphics/examples/instances/)

`example_instances`: 96 cubes, 12 columns by 8 rows, all instances of one Standard material, told apart by
their own parameter values and textures.

**Requirements:**
- It runs with 4 samples per pixel and `defaultStages()` with Opaque's `depth` set, and otherwise with the
  default options.
- The material is `graphics/examples/instances/cube_material.slang`, for the Standard model, built to `shaders/cube.spv`.
  Its block is
  `CubeParameters { float4 albedo; float4 roughnessMetalness; }`, 32 bytes, then `Texture2D<float4> pattern`
  and `SamplerState patternSampler`. Its albedo is `albedo.rgb` times the pattern's rgb at `uv0`, its alpha 1,
  its roughness and metalness `roughnessMetalness.x` and `.y`, its normal flat, with no emissive.
- A C++ struct matching the 32 bytes is checked against the layout header with `NGEN_CHECK_MATERIAL_SIZE`,
  and `NGEN_CHECK_MATERIAL_FIELD` for each field; the texture is checked as resource 0 with
  `NGEN_CHECK_MATERIAL_TEXTURE` and the sampler as resource 1 with `NGEN_CHECK_MATERIAL_RESOURCE`.
- `create` makes one material, makes the 96 instances from it with `createInstance`, then destroys it, so the
  cubes show that instances outlive their base. That material has the first cube's values.
- Four 8 × 8 `R8G8B8A8Unorm` textures are generated in code, of white (255) and dark (64) grey, opaque: 0 is
  all white; 1 a checkerboard of 1-texel squares; 2 vertical stripes (along v) 2 texels wide; 3 white with a
  dark border 1 texel wide. The checkerboard and the stripes are white at texel (0, 0). They share one sampler
  of `Nearest` filters and `Repeat` addressing.
- The cube at column c, from 0 at the left, and row r, from 0 at the top, has: albedo component k
  `0.5 + 0.4 × cos(2π × (c / 12 − k / 3))` for k = 0, 1, 2, and the unused `albedo.a` 1; roughness
  `0.1 + 0.1 × r`; metalness 0; and texture (c + r) mod 4.
- Every cube is the shared cube, written once at start-up into one `Vertex` and one `Index` buffer, at the
  *Tunables*' scale s, centred at ((c − 5.5) × d, (3.5 − r) × d, 0), d
  being the spacing: its `world` is the translation × Rx(0.5 rad) × Ry(ωt + 0.2 × (12r + c)) × the scale, ω
  being the turn speed and t the seconds since the scene's `create`, read when the frame is drawn. The camera,
  set on Opaque, looks down −Z from (0, 0, 8.5) with `makeProjection`.
- Each frame's list holds the 96 mesh items in row order, ambient (0.1, 0.1, 0.1) and one white
  directional light of direction (−0.4, −1, −0.6) and the *Tunables*' intensity, which lights every cube.

**Acceptance:**
- On a `FakeDevice` with a window attached, once `create` returns there is one more live pipeline and one more
  live shader than before it once frames complete, 96 live materials, and one live 65536-byte `Uniform`
  buffer. A rendered frame records one `bindPipeline`, 96 `bindGroup(Material)`, each of a different group,
  and 96 `drawIndexed(36)`. After the scene's `destroy` and its frames finish, no texture, sampler or material
  of it is live.
- Started with the compiled material missing, `example_instances` prints an error naming `shaders/cube.spv`
  and exits with status 1, printing nothing to `stdout`.
- Run normally and closed, it exits with status 0 and prints nothing to `stdout` or `stderr`.

## Tunables

| Knob | Range | Default | Final |
|---|---|---|---|
| Turn speed ω | 0 – 3 rad/s | 0.6 | 0.6 |
| Cube scale s | 0.3 – 0.7 | 0.6 | 0.6 |
| Spacing d | 0.8 – 1.2 | 1 | 1 |
| Light intensity | 0 – 10 | 3 | 3 |
