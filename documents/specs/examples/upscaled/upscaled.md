# Upscaled example — Spec

> - **Template:** v1 · **ID:** example-upscaled
> - **Status:** ready
> - **Blocked by:** [Example application](../example.md), [Sprites example](../sprites/sprites.md), [Renderer](../../graphics/renderer/renderer.md), [Materials](../../graphics/renderer/material/material.md), [Material build](../../graphics/renderer/material_build/material_build.md), [Material store](../../graphics/renderer/material_store/material_store.md), [Forward lighting](../../graphics/renderer/lighting/lighting.md), [RHI](../../graphics/rhi/rhi.md), [RHI descriptions](../../graphics/rhi/descriptions/descriptions.md)
> - **Background (not needed to build):** Feature: [Example application](../README.md) · Design: [renderer](../../../design/renderer.md) · Technical: [renderer](../../../technical/renderer.md) · Inputs: none

## Goal

`example_upscaled` draws a turning die at a resolution that can be lower than the window's, stretches it to fill the window, and
draws sprites over it at the window's own resolution. Its arguments give the most the die's resolution may be and its samples per
pixel, so full and reduced resolution can be compared. The upscaling is the example's own, through what the renderer gives every
game: a texture to draw the scene into, and a sprite that shows it. It is a `Scene` run by the
[Example application](../example.md)'s `run`.

## Scope

**In:** the arguments, the render size, the die's material, the textures it is drawn to, and the sprite that upscales it.

**Out (non-goals):**
- Any filter but the sampler's linear one, sharpening, and upscaling from several frames.
- Changing the resolution or the samples while it runs, and choosing them from how long a frame takes.
- Any part of the upscaling in `ngen_renderer` or `example_support`.

## Constraints and key decisions

- It is not built for Android.
- Its code opens with a comment saying how a frame goes from the scene's texture to the window, and what is drawn at which
  resolution, because it is what a game reads to draw its scene below the display's resolution.
- The resolution asked for is a maximum for each side, never a size to reach: the scene is drawn in the window's shape, at the
  largest size within the maximum that is not above the window's.
- The frame is drawn the same way at every resolution, the window's own included, so two runs differ only in the size and
  the samples of the scene's textures.
- `example_upscaled_tests` tests the arguments, the render size, the scene on the fake device and, labelled `gpu`, its
  material's output.

**The frame.** The window's size is taken as W × H, each side at least 1. The render size R is `renderSize` of W × H and the
maximum asked for, and n is the samples asked for.

| Texture | Format | Size | Samples |
|---|---|---|---|
| Scene | `R8G8B8A8Unorm` | R | n |
| Scene depth | `Depth` | R | n |

| Draw | Stage list and stage | Draws to |
|---|---|---|
| action 0: the die | "Scene", Opaque with depth | Scene, Scene depth |
| main: a sprite of Scene at (0, 0), W × H | main, PostProcess | the window |
| main: the sprites example's sprites | main, UI | the window |

## Modules and interfaces

### Upscaled example  (example/upscaled/)

`example_upscaled`: reads its arguments, loads its material, creates the die and the textures that follow the render size, and
draws the frame above.

**Interface:**
- `struct UpscaledOptions { platform::PixelSize maximum = {rhi::kMaxTextureSize, rhi::kMaxTextureSize}; uint32_t sampleCount = 1; }`:
  the most each side of the scene's resolution may be, and its samples per pixel.
- `std::expected<UpscaledOptions, ngen::Error> parseUpscaledOptions(std::span<const char *const> arguments)`: the options the
  arguments give, the program's name not among them.
- `platform::PixelSize renderSize(platform::PixelSize window, platform::PixelSize maximum)`: the size the scene is drawn at.
- `renderer::RendererConfiguration upscaledConfiguration(uint32_t sampleCount)`: `defaultStages()`, and one texture stage list,
  "Scene": target `{R8G8B8A8Unorm, sampleCount}`, one stage, Opaque, with `depth`, and the *Tunables*' clear colour with alpha 1.

**Requirements:**
- The arguments are `--max-size <width>x<height>` and `--samples <n>`, each optional, in either order, the value being the
  argument after the name. One not given keeps its default, and the last counts when one is given twice.
- `<width>` and `<height>` are whole numbers from 1 to `kMaxTextureSize`, in decimal digits alone, and `<n>` is 1, 2, 4 or 8. Any
  other value, a missing one, and an argument that is neither name are `InvalidArgument`, whose message names the argument and,
  for a value, says what it takes.
- `main` parses the arguments first, then loads the material. A failure of either is reported with `reportFailure` and
  exits with status 1, before `run`.
- `renderSize` takes each side of the window's size as at least 1, giving W × H, and with M the maximum's width and N its
  height gives:
  - W × H when W ≤ M and H ≤ N;
  - otherwise, when W × N ≥ H × M, a width of M and a height of H × M / W;
  - otherwise a height of N and a width of W × N / H.

  The computed side is rounded to the nearest whole number and is at least 1. The products are computed without overflow for
  any window.
- It runs with `upscaledConfiguration` of the samples asked for, and otherwise the default options, so the window itself has one
  sample per pixel. A sample count the device cannot draw with is a start-up failure, with the device's error. `create` fails with
  `Internal` when the renderer lacks the "Scene" list or a stage the scene draws in.
- It draws the [Example application](../example.md)'s shared die, with its spots' texture. Its `world` is Rx(0.5 rad) × Ry(ωt), ω
  being the *Tunables*' turn speed and t the seconds since `create`. The camera is at (0, 0, 3) looking down −Z, with
  `makeProjection` of W × H, the shape the die is seen in once stretched.
- The list of action 0 has the *Tunables*' ambient colour and one white directional light of direction (−0.4, −1, −0.6) and the
  *Tunables*' intensity, which lights the die.
- The material is `example/upscaled/die_material.slang`, for the Standard model with two UV sets, built to `shaders/die.spv`, and
  named for "Scene" alone. Its block is `DieParameters { float4 albedoRoughness; float4 spotAlbedo; }`, 32 bytes (rgb the die's
  albedo and a its roughness; rgb the spots' albedo, a 0), then `Texture2D<float4> spots` and `SamplerState spotsSampler`, checked
  against its layout header as the other examples' are. Its albedo is the `lerp` from the die's to the spots' by the texture's
  red at `uv1`. It emits nothing, and its alpha is 1.
- One sampler, of `Linear` filters and `ClampToEdge` addressing, is the spots' and that of the sprite that shows Scene. That
  sprite has layer 0 and the default `uv` and `tint`.
- `draw` makes the two textures when R differs from the size they were made for, the first frame included, and destroys those
  they replace first. A failure is returned, and leaves nothing that `destroy` misses.
- The scene owns a sprites scene, the [sprites example](../sprites/sprites.md)'s, created last, drawn after the sprite that shows
  Scene and destroyed first. Its code is compiled into `example_upscaled` too.

**Acceptance:**
- `renderSize` gives:

  | Window | Maximum | Render size |
  |---|---|---|
  | 640 × 480 | 1920 × 1080 | 640 × 480 |
  | 2000 × 1080 | 1920 × 1080 | 1920 × 1037 |
  | 1920 × 2000 | 1920 × 1080 | 1037 × 1080 |
  | 3840 × 2160 | 1920 × 1080 | 1920 × 1080 |
  | 640 × 480 | 320 × 240 | 320 × 240 |
  | 5000 × 1 | 100 × 100 | 100 × 1 |
  | 641 × 0 | 4096 × 4096 | 641 × 1 |
- No arguments give a maximum of 4096 × 4096 and 1 sample; `--samples 4 --max-size 1920x1080` gives 1920 × 1080 and 4.
- Each of these is `InvalidArgument` naming `--max-size`: a value of `1920`, `0x1080`, `4097x1080`, `1920x1080x1`, `-1x1080` and
  `1920X1080`, and none. Each of these is one naming `--samples`: `3`, `0`, `four`, and none. `--scale` is one naming `--scale`.
- On a `FakeDevice` with a 640 × 480 window attached and a maximum of 320 × 240, a frame draws, in this order, to Scene (with
  depth, one `drawIndexed(36)`), then to the swap chain image twice: one sprite covering 640 × 480 that names Scene, then the
  sprites example's three. No `Warning` or `Error` is sent. Scene and its depth are 320 × 240, of 1 sample; with 4 samples asked
  for, of 4.
- With that maximum, a `draw` at 1280 × 960 after one at 640 × 480 makes no texture, and its sprite covers 1280 × 960. A `draw` at
  640 × 240 then makes textures of 320 × 120, and `liveTextures()` is what it was once frames complete. After the scene's `destroy`
  and its frames finish, nothing of it is live.
- `materials()` has one entry once the scene is created, whose material is live and whose source exists, and after `replaceShader`
  for it the next frame's mesh item has another pipeline. It is empty before `create` and after `destroy`.
- With a die's albedo of (0.6, 0.4, 0.2), a spots' albedo of (0.1, 0.3, 0.5) and roughness 0.8, drawn with no lights and ambient
  (1, 1, 1) at exposure 1, the material gives (0.1, 0.3, 0.5) where the spots' texture is white at `uv1` and (0.6, 0.4, 0.2) where
  it is black. In black ambient, lit and seen head on by one directional light of intensity π, each has 0.0244 more in every channel.
- Started with `--samples 3`, `example_upscaled` prints an error naming `--samples` and exits with status 1, printing nothing to
  `stdout`. Started with the compiled material missing, it does so naming `shaders/die.spv`.
- Run normally and closed, it exits with status 0 and prints nothing to `stdout` or `stderr`.

## Tunables

| Knob | Range | Default | Final |
|---|---|---|---|
| Turn speed ω | 0 – 3 rad/s | 0.6 | |
| Die albedo / roughness | each 0 – 1 | (0.6, 0.05, 0.05) / 0.4 | |
| Spots' albedo | each 0 – 1 | (0.9, 0.9, 0.9) | |
| Ambient | each 0 – 1 | (0.05, 0.05, 0.05) | |
| Light intensity | 0 – 10 | 3 | |
| Clear colour (alpha 1) | each 0 – 1 | (0.02, 0.02, 0.03) | |

## Build

**Milestone:** [Upscaled rendering](../../README.md)

**Read first:** `example/photometric/` (the closest scene: the shared die, drawn to textures that follow the window) and its tests,
`example/mesh/mesh.cpp` (a sprite that shows a texture, and an owned sprites scene), `example/support/scene.h`,
`example/support/texture.h`, `example/support/die.h`, `example/support/failure.h`, `example/tests/scene_fixture.h`,
`example/tests/ivory_material_tests.cpp`, `example/tests/missing_shader.cmake`, `example/CMakeLists.txt`.

**Touchpoints:**

| Path / symbol | Create / modify | Kind |
|---|---|---|
| `example/upscaled/main.cpp`, `upscaled.h`, `upscaled.cpp`, `die_material.slang` | create | code |
| `example/tests/upscaled_tests.cpp`, `example/tests/die_material_tests.cpp` | create | code |
| `example/CMakeLists.txt` | modify | config |
| `example/readme.md`, `readme.md` | modify | code |

**Fixed:** the target names, paths, arguments and the interface above. Each created file opens with
`// Spec: example-upscaled. Behaviour changes go through it.`
**Free:** whether the arguments and the render size have files of their own, the split of `upscaled.cpp` into helpers, and how the
run with a wrong argument is tested.
**Guardrails:**
- The sprite that shows Scene is sized from the window's W × H and the textures from R: the two agree only when the maximum is no
  smaller than the window.
- The samples asked for are the "Scene" list's and its textures', and `RunOptions::sampleCount` stays 1, because the window holds
  only sprites.
- The textures follow R, not the window: resizing a window that is past the maximum in the same shape remakes nothing.

**Done when:**
- *Agent-checkable:* every requirement and acceptance criterion above is covered by a test, bar the run that is closed by hand ·
  CLAUDE.md's checks pass for the machine in use, existing tests each checking what they checked.
- *Human check:* from the example's build folder, run `./example_upscaled`, then `./example_upscaled --max-size 320x240`, then the
  second again with `--samples 4`. The die fills the same part of the window each time. In the second it is visibly softer and its
  edges coarser, and in the third its edges are smoother. The sprites over it are equally sharp in all three. Resize the window to
  a wide and then a tall shape: the die is never stretched out of shape. Close each, and see that it printed nothing.

**Delegation:** Sonnet implementer, full review: a new example with stated requirements, and the pattern games will copy. Its knobs
are settled by `L-tweak` at the human check.
