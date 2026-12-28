# Photometric example — Spec

> - **Template:** v1 · **ID:** example-photometric
> - **Status:** ready
> - **Blocked by:** [Example application](../example.md) › `Shared die`, [Forward lighting](../../graphics/renderer/lighting/lighting.md) › `Photometric lights and exposure`, [Tone mapper](../../graphics/tone_mapper.md), [Renderer](../../graphics/renderer/renderer.md), [Materials](../../graphics/renderer/material/material.md), [Material build](../../graphics/renderer/material_build/material_build.md), [Material store](../../graphics/renderer/material_store/material_store.md), [RHI](../../graphics/rhi/rhi.md), [RHI descriptions](../../graphics/rhi/descriptions/descriptions.md)
> - **Background (not needed to build):** Feature: [Example application](../README.md) · Design: [renderer](../../../design/renderer.md) · Technical: [renderer](../../../technical/renderer.md) · Inputs: none

## Goal

`example_photometric` draws one turning die twice, side by side: on the left in sunlight, on the right in a dark room by a
household bulb. The lights have their real values, over a thousand times apart, and each side has the exposure a camera would
use there, so both dice look well lit. Its spots glow faintly in nits, which shows by the bulb and is lost in the
sun. It is a `Scene` run by the [Example application](../example.md)'s `run`.

## Scope

**In:** the die's material, the two views with their lights, exposures and textures, and their tone mapping.

**Out (non-goals):**
- Bloom, automatic exposure, sprites, and changing a value while it runs.

## Constraints and key decisions

- It is not built for Android.
- Its code opens with a comment saying how light values, an exposure and the tone mapper fit together, because it is what a
  game reads to light a scene in real units.
- `example_photometric_tests` tests the scene on the fake device and, labelled `gpu`, its material's output.

**The frame.** The window's size is taken as W × H, each side at least 1 and at most `kMaxTextureSize`. A view is
V × H, V being W halved, rounded up.

| Texture | Format | Size | Samples |
|---|---|---|---|
| Sun, Room | `R16G16B16A16Float` | V × H | 4 |
| Depth, used by both | `Depth` | V × H | 4 |

| Draw | Stage list and stage | Draws to |
|---|---|---|
| action 0: the die in the sun | "View", Opaque with depth | Sun, Depth |
| action 1: the die by the bulb | "View", Opaque with depth | Room, Depth |
| main: two tone mapping items | main, PostProcess | the window: Sun over (0, 0, 0.5, 1), Room over (0.5, 0, 0.5, 1) |

## Modules and interfaces

### Photometric example  (example/photometric/)

`example_photometric`: loads its material, creates the die, the tone mapper and the textures that follow the window's size,
and draws the frame above.

**Requirements:**
- It runs with the default options but for the renderer's configuration: `defaultStages()`, and one texture stage list,
  "View" (target `{R16G16B16A16Float, 4}`, stage Opaque with `depth`, clear (0, 0, 0, 1)). `create` fails with `Internal` when the
  renderer lacks that list or a stage the scene draws in.
- It draws the [Example application](../example.md)'s shared die, with its spots' texture and a sampler of `Linear` filters and
  `ClampToEdge` addressing. Both views draw it with the same `world`, Rx(0.5 rad) × Ry(ωt), ω being the *Tunables*' turn speed and
  t the seconds since `create`, from the same camera: at (0, 0, 3) looking down −Z, with `makeProjection` of V × H.
- The material is `example/photometric/ivory_material.slang`, for the Standard model with two UV sets, built to
  `shaders/ivory.spv`, and named for "View" alone. Its block is
  `IvoryParameters { float4 albedoRoughness; float4 spotAlbedo; float4 glow; }`, 48 bytes (rgb the die's albedo and a its roughness;
  rgb the spots' albedo, a 0; rgb the glow's colour, a its luminance in nits), then `Texture2D<float4> spots` and
  `SamplerState spotsSampler`, checked against its layout header as the other examples' are. With s the texture's red at
  `uv1`, its albedo is the `lerp` from the die's to the spots' by s, its emissive the glow's colour × s and its emissive strength the
  luminance.
- The Sun's list has one directional light of direction (−0.4, −1, −0.6), and the Room's one point light at the bulb's position with
  range 10 and intensity `candelaOf` its lumens. Each light lights the die in its own list. Lights, ambient colours and EV100s are the
  *Tunables*'.
- The tone mapper is made for the swap chain's target. `draw` makes the three textures and the tone mapper's two groups when V × H
  differs from the size they were made for, the first frame included, and destroys those they replace first. A failure is
  returned, and leaves nothing that `destroy` misses.

**Acceptance:**
- On a `FakeDevice` with a 640 × 480 window attached, a frame draws, in this order, to Sun and to Room (each with depth, one
  `drawIndexed(36)`), then to the swap chain image (two `draw(4)`), with no `Warning` or `Error`. The textures are 320 × 480.
- With the *Tunables*' defaults, the Sun's light pool holds an exposure of 2.543e-5 and a light of (2.543, 2.543, 2.543), and the
  Room's an exposure of 0.02604 and a light whose red is 1.658, each within 0.1%.
- After `draw` with 641 × 0, the textures are 321 × 1, and `liveTextures()` is what it was once frames complete. A further `draw` at
  that size makes no texture and no group. After the scene's `destroy` and its frames finish, nothing of it is live.
- Drawn with no light, black ambient and an exposure of 0.01, a glow of colour (1, 0.5, 0.25) and 80 nits gives
  (0.8, 0.4, 0.2) where the spots' texture is white and black where it is black.
- Started with the compiled material missing, `example_photometric` prints an error naming `shaders/ivory.spv` and exits with
  status 1, printing nothing to `stdout`.
- Run normally and closed, it exits with status 0 and prints nothing to `stdout` or `stderr`.

## Tunables

| Knob | Range | Default | Final |
|---|---|---|---|
| Turn speed ω | 0 – 3 rad/s | 0.6 | |
| Die albedo / roughness | each 0 – 1 | (0.7, 0.66, 0.58) / 0.4 | |
| Spots' albedo | each 0 – 1 | (0.03, 0.03, 0.03) | |
| Glow colour | each 0 – 1 | (1, 0.35, 0.05) | |
| Glow luminance | 0 – 1000 nits | 20 | |
| Sun | 1,000 – 120,000 lux | 100,000, white | |
| Sky, the Sun's ambient | 0 – 10,000 nits, each channel | (3000, 4500, 6500) | |
| Sun's EV100 | 10 – 17 | 15 | |
| Bulb | 100 – 3,000 lm | 800 | |
| Bulb's colour | each 0 – 1 | (1, 0.8, 0.55) | |
| Bulb's position | each −3 – 3 m | (0.8, 1.0, 1.3) | |
| Room's ambient | 0 – 20 nits, each channel | (1, 0.9, 0.8) | |
| Room's EV100 | 0 – 9 | 5 | |

## Build

**Milestone:** [Photometric lighting](../../README.md)

**Read first:** `example/post_effects/` (textures that follow the window, a scene drawn through actions) and its tests,
`example/mesh/` (a die with two UV sets), `example/support/die.h`, `ngen_renderer/include/ngen/renderer/tone_mapper.h`,
`ngen_renderer/include/ngen/renderer/lighting.h`, `example/tests/scene_fixture.h`, `example/tests/material_quad.h`, `example/CMakeLists.txt`.

**Touchpoints:**

| Path / symbol | Create / modify | Kind |
|---|---|---|
| `example/photometric/main.cpp`, `photometric.h`, `photometric.cpp`, `ivory_material.slang` | create | code |
| `example/tests/photometric_tests.cpp`, `example/tests/ivory_material_tests.cpp` | create | code |
| `example/CMakeLists.txt` | modify | config |
| `example/readme.md` | modify | code |

**Fixed:** the target names and paths above. Each created file opens with
`// Spec: example-photometric. Behaviour changes go through it.`
**Free:** the split of `photometric.cpp` into helpers.
**Guardrails:**
- The tone mapping items are made in `draw` each frame, because their push constants last for one `render`.
- The glow is in nits, so the material passes it on unexposed: Standard applies the exposure.

**Done when:**
- *Agent-checkable:* every requirement and acceptance criterion above is covered by a test, bar the run that is closed by hand ·
  CLAUDE.md's checks pass for the machine in use, existing tests each checking what they checked.
- *Human check:* run `example_photometric`: the same ivory die turns on both sides, neither washed out nor too dark. On the left it is
  in crisp white sunlight with dark spots; on the right it is in warm light, its spots glowing orange. Resize the window by its edge: both views
  follow, with no flicker. Close it, and see that it printed nothing.

**Delegation:** Sonnet implementer, full review: a new example, and the pattern games will copy. Its knobs are settled by `L-tweak` at
the human check.
