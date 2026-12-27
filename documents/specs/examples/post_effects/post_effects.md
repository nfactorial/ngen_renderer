# Post effects example — Spec

> - **Template:** v1 · **ID:** example-post-effects
> - **Status:** ready
> - **Blocked by:** [Example application](../example.md) › `Scenes that draw to textures`, [Example application](../example.md) › `Shaders with several fragment entries`, [Renderer](../../graphics/renderer/renderer.md) › `Draw item resources`, [Example application](../example.md), [Sprites example](../sprites/sprites.md), [Renderer](../../graphics/renderer/renderer.md), [Materials](../../graphics/renderer/material/material.md), [Material build](../../graphics/renderer/material_build/material_build.md), [Material store](../../graphics/renderer/material_store/material_store.md), [Forward lighting](../../graphics/renderer/lighting/lighting.md), [RHI](../../graphics/rhi/rhi.md), [RHI descriptions](../../graphics/rhi/descriptions/descriptions.md)
> - **Background (not needed to build):** Feature: [Example application](../README.md) · Design: [renderer](../../../design/renderer.md) · Technical: none · Inputs: none

## Goal

`example_post_effects` draws a scene with parts brighter than the display can show into a high-dynamic-range
texture, then adds bloom and tone mapping and draws sprites over the result. The bloom and tone mapping are
the example's own code: full-screen draws with its own shaders and pipelines, through what the renderer
gives every game. It is a `Scene` run by the [Example application](../example.md)'s `run`.

## Scope

**In:** the lit scene, the textures it is drawn through, the bloom and tone mapping shaders, their pipelines and
bind groups, and the sprites over the result.

**Out (non-goals):**
- Automatic exposure, lens effects, and bloom over several sizes of texture.
- Any part of the effects in `ngen_renderer` or `example_support`.

## Constraints and key decisions

- It is not built for Android.
- Its code opens with a comment saying how a frame goes from the scene to the window, because it is what a game
  reads to make effects of its own.
- `example_post_effects_tests` tests the scene on the fake device and, labelled `gpu`, its effect shaders' output.

**The frame.** The window's size is taken as W × H, each side at least 1 and at most `kMaxTextureSize`; half size
is each side halved, rounded up.

| Texture | Format | Size | Samples |
|---|---|---|---|
| Scene | `R16G16B16A16Float` | W × H | 4 |
| Scene depth | `Depth` | W × H | 4 |
| Bloom A, Bloom B | `R16G16B16A16Float` | half size | 1 |

| Draw | Stage list and stage | Samples | Draws to |
|---|---|---|---|
| action 0: the cubes | "Scene", Opaque with depth | | Scene, Scene depth |
| action 1: bright pass | "Effect", Effect | Scene | Bloom A |
| action 2: blur across | "Effect", Effect | Bloom A | Bloom B |
| action 3: blur down | "Effect", Effect | Bloom B | Bloom A |
| main: tone mapping | main, PostProcess | Scene, Bloom A | the window |
| main: sprites | main, UI | the sprites example's textures | the window |

## Modules and interfaces

### Post effects example  (example/post_effects/)

`example_post_effects`: loads its material and its effects' shader, creates the cubes, the effects' pipelines and
the textures that follow the window's size, and draws the frame above.

**Requirements:**
- It runs with the default options but for the renderer's configuration: `defaultStages()`, and the texture stage
  lists "Scene" (target `{R16G16B16A16Float, 4}`, stage Opaque with `depth`, clear (0.01, 0.01, 0.02, 1)) and "Effect"
  (target `{R16G16B16A16Float, 1}`, stage Effect, no depth).
- The scene is five shared cubes at scale 0.6, centred at ((i − 2) × 1.1, 0, 0) for i = 0 to 4, each `world` the
  translation × Rx(0.5 rad) × Ry(ωt + 0.4 × i) × the scale, ω being the *Tunables*' turn speed and t the seconds since
  `create`. The camera looks down −Z from (0, 0, 5) with `makeProjection` of the Scene texture's size. Ambient is
  (0.05, 0.05, 0.05), and one white directional light of direction (−0.4, −1, −0.6) and the *Tunables*' intensity lights
  every cube.
- The cubes are one Standard material, `example/post_effects/glow_material.slang`, built to `shaders/glow.spv`, and
  four instances of it, drawn in "Scene" alone. Its block is
  `GlowParameters { float4 albedo; float4 roughnessMetalness; float4 emissive; }`, 48 bytes (rgb and a 1; x and y; rgb
  the glow's colour, a its strength), with no resources, checked against its layout header as the other examples'
  are. Cubes 0, 2 and 4 are grey, albedo (0.5, 0.5, 0.5), roughness 0.4, with no emissive. Cubes 1 and 3 are albedo
  (0.05, 0.05, 0.05), roughness 0.6, and glow orange (1, 0.35, 0.05) and blue (0.1, 0.4, 1) at the *Tunables*' glow strength.
- The effects are one Slang module, `example/shaders/post_effects.slang`, built to `shaders/post_effects.spv`, with
  the vertex entry `vertexMain` and the fragment entries `brightMain`, `blurMain` and `toneMapMain`. `vertexMain` makes
  one triangle covering the target from the vertex index, which it reads as `SV_VulkanVertexID`, with (u, v) (0, 0) at
  the target's top left and (1, 1) at its bottom right, and applies the frame group's rotation to its clip position.
- Each effect is a draw item of 3 vertices with no vertex buffer, 16 bytes of push constants (a `float4`, unused parts
  0) and a `Material` group, its bindings from 0 in the order given:

  | Entry | Group | Push constants | Output, alpha 1 |
  |---|---|---|---|
  | `brightMain` | the sampler, the texture | x the threshold T | c × max(m − T, 0) / max(m, 0.0001), c the sample and m its largest component |
  | `blurMain` | the sampler, the texture | xy the step s, in (u, v) | the sum over k = −4 to 4 of wₖ × the sample at (u, v) + k × s |
  | `toneMapMain` | the sampler, Scene, Bloom A | x the exposure E, y the bloom strength B | encode(1 − exp(−E × (scene + B × bloom))) |

  wₖ is exp(−k² / 8) divided by the sum of exp(−j² / 8) over j = −4 to 4. `encode` is the sRGB encoding of each
  component (12.92 × x up to 0.0031308, else 1.055 × x^(1/2.4) − 0.055), because the swap chain stores the values as
  given. s is (r / width, 0) across and (0, r / height) down, of the Bloom textures' size, r being the *Tunables*' blur
  radius.
- The bright and blur pipelines have the target `{R16G16B16A16Float, 1}`, and the tone mapping one the swap chain's. None
  blends, culls or uses depth. The one sampler has `Linear` filters and `ClampToEdge` addressing.
- `draw` makes the four textures and the four groups that name them when W × H differs from the size they were made for,
  the first frame included, and destroys those they replace first. A failure is returned, and leaves nothing that
  `destroy` misses.
- The scene owns a sprites scene, the [sprites example](../sprites/sprites.md)'s, created last, drawn after the tone mapping
  item and destroyed first. Its code is compiled into `example_post_effects` too.

**Acceptance:**
- On a `FakeDevice` with a 640 × 480 window attached, a frame draws, in this order, to: Scene (with depth, 5
  `drawIndexed(36)`), Bloom A, Bloom B, Bloom A (one `draw(3)` each), then the swap chain image twice (one `draw(3)`, then
  the sprites), with no `Warning` or `Error` message. The Scene texture is 640 × 480 and the Bloom ones 320 × 240.
- After `draw` with 641 × 0, they are 641 × 1 and 321 × 1, and `liveTextures()` is what it was once frames complete. A
  further `draw` at that size makes no texture and no group. After the scene's `destroy` and its frames finish, nothing of
  it is live.
- Drawn over a texture of one colour, each into a `UNORM` image, within 2 of 255: `brightMain` with T = 0.4 gives
  (0.4, 0.2, 0.1) for (0.8, 0.4, 0.2), and black for (0.4, 0.4, 0.4); `blurMain` gives (0.8, 0.4, 0.2) for itself, with any s;
  `toneMapMain` with E = 1 and B = 0.5, Scene (0.75, 0.25, 0) and Bloom A (0.5, 0.5, 0) gives (0.817, 0.660, 0).
- Started with either compiled file missing, `example_post_effects` prints an error naming it (`shaders/glow.spv` or
  `shaders/post_effects.spv`) and exits with status 1, printing nothing to `stdout`.
- Run normally and closed, it exits with status 0 and prints nothing to `stdout` or `stderr`.

## Tunables

| Knob | Range | Default | Final |
|---|---|---|---|
| Turn speed ω | 0 – 3 rad/s | 0.6 | |
| Light intensity | 0 – 10 | 3 | |
| Glow strength | 0 – 20 | 6 | |
| Bright threshold T | 0 – 4 | 1 | |
| Blur radius r | 0.5 – 4 texels | 1.5 | |
| Bloom strength B | 0 – 2 | 0.6 | |
| Exposure E | 0.1 – 4 | 1 | |

## Build

**Milestone:** [Render to texture](../../README.md)

**Read first:** `example/instances/` (instances and their tests), `example/mesh/mesh.cpp` (a scene that owns the sprites scene), `example/support/`, `example/shaders/triangle.slang`, `ngen_renderer/shaders/sprite.slang` (the vertex index),
`example/tests/scene_fixture.h`, `ngen_renderer/tests/material_draw.h`, `ngen_rhi_vulkan/tests/offscreen_test.h`, `example/CMakeLists.txt`.

**Touchpoints:**

| Path / symbol | Create / modify | Kind |
|---|---|---|
| `example/post_effects/main.cpp`, `post_effects.h`, `post_effects.cpp`, `glow_material.slang` | create | code |
| `example/shaders/post_effects.slang` | create | code |
| `example/tests/post_effects_tests.cpp`, `example/tests/post_effects_shader_tests.cpp` | create | code |
| `example/CMakeLists.txt` | modify | config |
| `example/readme.md` | modify | code |

**Fixed:** the target names and paths above. Each created file opens with `// Spec: example-post-effects. Behaviour changes go through it.`
**Free:** the split of `post_effects.cpp` into helpers, and which cube holds the base material.
**Guardrails:**
- An action samples textures an earlier action drew, never its own target: the blur goes from A to B and back.
- The tone mapping group names two textures, so it is remade when either is.

**Done when:**
- *Agent-checkable:* every requirement and acceptance criterion above is covered by a test, bar the run that is closed by hand · CLAUDE.md's
  checks pass for the machine in use, existing tests each checking what they checked.
- *Human check:* run `example_post_effects`: five cubes turn in a row, the second glowing orange and the fourth blue, each with a soft halo
  of its colour, the grey ones lit with none; the glowing faces keep their colour instead of turning flat white; the three sprites
  are sharp over them. Resize the window by its edge: the picture follows with no flicker and no stretched frame left behind. Close it, and see
  that it printed nothing.

**Delegation:** Sonnet implementer, full review: a new example, and the pattern games will copy. Its knobs are settled by `L-tweak` at the human check.
