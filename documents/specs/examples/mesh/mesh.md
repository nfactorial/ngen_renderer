# Mesh example — Spec

> - **Template:** v1 · **ID:** example-mesh
> - **Status:** built
> - **Blocked by:** [Example application](../example.md), [Sprites example](../sprites/sprites.md), [Renderer](../../graphics/renderer/renderer.md), [Materials](../../graphics/renderer/material/material.md), [Material build](../../graphics/renderer/material_build/material_build.md), [Material store](../../graphics/renderer/material_store/material_store.md), [Forward lighting](../../graphics/renderer/lighting/lighting.md), [RHI](../../graphics/rhi/rhi.md)
> - **Background (not needed to build):** Feature: [Example application](../README.md) · Design: [renderer](../../../design/renderer.md) · Technical: none · Inputs: none

## Goal

`example_mesh` draws a lit, turning die with glowing spots, and the
[sprites example](../sprites/sprites.md)'s sprites over it. The die is the shared cube with a second
UV set, drawn with a Standard material that uses its index of refraction, specular colour and
emissive strength. It is a `Scene` run by the [Example application](../example.md)'s `run`.

## Scope

**In:** the die's vertices, spots' texture, material, camera and light, and the sprites drawn over it.

**Out (non-goals):** loading images from files.

## Constraints and key decisions

- It runs with `opaqueDepthConfiguration()` (`defaultStages()` with Opaque's `depth` set, and the default
  clear colour), and otherwise with the default options. Its scene owns a sprites scene, created after the
  die's resources, drawn after the mesh item and destroyed first, so its UI stage holds exactly the
  sprites example's three sprites.
- It draws the shared cube with two UV sets, in one `Vertex` buffer of stride 56, each shared vertex, then its
  `uv1`, and one `Index` buffer, both written once at start-up. Its faces are numbered in the order +X 1, −X 6, +Y 2,
  −Y 5, +Z 3, −Z 4, so opposite faces add up to 7. The face
  numbered k has the cell at column (k − 1) mod 3 and row (k − 1) div 3 of a grid of 3 columns and 2 rows over the
  texture: `uv1` is ((column + uv0.x) / 3, (row + uv0.y) / 2). Its material and its mesh item have `vertexLayout`
  `TwoUvSets`.
- The spots' texture is 192 × 128 `R8G8B8A8Unorm`, generated in code, opaque: white where a texel's centre is within 7
  texels of a spot's centre, else black. Cell k is 64 × 64 texels and has k spots, laid out as on a die, at 16, 32 and 48
  texels across and down it: 1 the middle; 2 the opposite corners at (16, 16) and (48, 48); 3 those and the middle; 4 the
  corners; 5 those and the middle; 6 two columns of three. Its sampler has `Linear` filters and `ClampToEdge`
  addressing.
- The material is `example/mesh/mesh_material.slang`, for the Standard model, built with
  `ngen_compile_material` to `shaders/mesh.spv`. Its `ParameterBlock` at set 2 holds
  64 bytes of values: `float4 albedoAlpha` (rgb albedo, a alpha), `float4 surface` (x roughness, y metalness,
  z index of refraction, w specular weight), `float4 specularColor` (rgb, a 0) and `float4 emissive` (rgb the spots'
  colour, a the emissive strength), then `Texture2D<float4> spots` and `SamplerState spotsSampler`. They hold the
  *Tunables*' values, with alpha 1 and specular weight 1. `evaluate` returns them with a flat normal (0, 0, 1), and as
  emissive the spots' colour times `spots`' rgb at `uv1`. The description takes the material defaults (`Opaque`, back
  culling, counter-clockwise, `depth` true) with those 64 bytes, the texture and the sampler. The scene's `destroy`
  destroys the sprites scene, then the material, then the texture and sampler, then the two buffers.
- The camera is set on the Opaque stage each frame. Its `view` is the translation (0, 0, −3)
  (elements 12, 13, 14), so it sits at (0, 0, 3) looking down −Z with +Y up. Its `projection`
  is `makeProjection` of the size `draw` is given.
- The mesh item's `world` is Rx(0.5 rad) × Ry(ω·t): a turn about Y at the *Tunables*' turn
  speed ω under a fixed tilt about X, t being the seconds since the scene's `create`, read from
  `SDL_GetTicksNS` when the frame is drawn. Its `lights` names light 0 alone.
- Each frame the list's ambient colour is (0.05, 0.05, 0.05), and its one light is a
  `DirectionalLight` of direction (−0.4, −1, −0.6), colour (1, 1, 1) and the *Tunables*'
  intensity.
- It is not built for Android.
- `example_mesh_tests` tests the scene on the fake device and, labelled `gpu`, its material's output.

## Modules and interfaces

### Mesh example  (example/mesh/)

`example_mesh`: loads the die's material, creates its buffers, texture, sampler and material, and draws
the turning, lit die with the sprites over it. The sprites' code stays in `example/sprites/` and is
compiled into `example_mesh` too.

**Requirements:**
- The die's values are a C++ struct
  `MeshParameters { std::array<float, 4> albedoAlpha; std::array<float, 4> surface; std::array<float, 4> specularColor; std::array<float, 4> emissive; }`,
  checked with `NGEN_CHECK_MATERIAL_SIZE` and `NGEN_CHECK_MATERIAL_FIELD` for each field, with the texture as resource 0
  (`NGEN_CHECK_MATERIAL_TEXTURE`) and the sampler as resource 1 (`NGEN_CHECK_MATERIAL_RESOURCE`), against
  the layout header `ngen_compile_material` writes for `mesh_material.slang`; the description's
  `parameters` are its bytes.

**Acceptance:**
- Started with the compiled material missing, `example_mesh` prints an error naming
  `shaders/mesh.spv` and exits with status 1, printing nothing to `stdout`.
- Run normally and closed, it exits with status 0 and prints nothing to `stdout` or `stderr`.
- On a `FakeDevice` with a window attached, the vertex buffer `create` writes is 24 × 56 bytes. The
  +X face's `uv1` spans (0, 0) to (1/3, 1/2), and the −X face's (2/3, 1/2) to (1, 1). The texture's cell k has k separate
  white spots. A frame renders with no `Warning` or `Error`, and after the scene's `destroy` and its frames finish
  nothing of it is live.
- Drawn with no light on a quad whose `uv0` and `uv1` differ, the material gives the spots' colour times
  the emissive strength times the texture at `uv1`.

## Tunables

| Knob | Range | Default | Final |
|---|---|---|---|
| Turn speed ω | 0 – 3 rad/s | 0.6 | 0.6 |
| Die albedo | each 0 – 1 | (0.06, 0.08, 0.2) | (0.06, 0.08, 0.2) |
| Die index of refraction | 1 – 3 | 2.4 | 2.4 |
| Die specular colour | each 0 – 1 | (0.4, 0.8, 1) | (0.4, 0.8, 1) |
| Spots' colour | each 0 – 1 | (0.25, 0.2, 0.1) | (0.25, 0.2, 0.1) |
| Spots' emissive strength | 0 – 10 | 4 | 4 |
| Roughness / metalness | 0 – 1 | 0.4 / 0 | 0.4 / 0 |
| Light intensity | 0 – 10 | 3 | 3 |

## Pending changes

### Die on a sprite  [ready]

**Blocked by:** [Example application](../example.md) › `Scenes that draw to textures`, [Example application](../example.md)
**Milestone:** [Render to texture](../../README.md)

**Brief:** The mesh example draws its die a second time, from another camera, into a texture, and shows that texture on a fourth sprite. The die in
the window and the three sprites stay as they are. The texture has 4 samples per pixel and the window 1, so one material is seen drawn to two
kinds of target in one frame.

**Changes:**
- **Replace** (Goal): "and the [sprites example](../sprites/sprites.md)'s sprites over it." with "the [sprites example](../sprites/sprites.md)'s sprites
  over it, and a sprite showing the same die from another camera."
- **Replace** (Scope, In): "the die's vertices, spots' texture, material, camera and light, and the sprites drawn over it." with "the die's vertices, spots'
  texture, material, cameras and light, the textures its second view is drawn to, and the sprites drawn over it."
- **Replace** (Constraints): "It runs with `opaqueDepthConfiguration()` (`defaultStages()` with Opaque's `depth` set, and the default clear colour), and
  otherwise with the default options." with "It runs with `opaqueDepthConfiguration()` (`defaultStages()` with Opaque's `depth` set, and the default
  clear colour) and one texture stage list, \"Die view\": target `{R8G8B8A8Unorm, 4}`, one stage, Opaque, with `depth`, and the *Tunables*' clear colour with alpha 1; and otherwise with the default options. The renderer having no such list is a start-up failure."
- **Replace** (Constraints): "drawn after the mesh item and destroyed first, so its UI stage holds exactly the sprites example's three sprites." with
  "drawn after the mesh item and destroyed first. Its UI stage holds the sprites example's three sprites, then the view's."
- **Add** (Constraints, after the item on the camera): "- The view is drawn each frame by one action of \"Die view\" into a 256 × 256 `R8G8B8A8Unorm` render
  target of 4 samples, with a `Depth` one of the same size and samples, both made by `create`. Its list has the die's mesh item, moved to that
  list's Opaque stage, with the same `world`, ambient colour and light, and a camera whose `view` is the translation (0, 0, −3) × Rx(0.6 rad) ×
  Ry(−0.8 rad) and whose `projection` is `makeProjection` of 256 × 256, so it looks down on the die from one side.
  - The view's sprite shows that texture in the UI stage, at (416, 256), 192 × 192, layer 2, with the spots' sampler."
- **Replace** (Constraints): "The description takes the material defaults (`Opaque`, back culling, counter-clockwise, `depth` true) with" with "The
  description takes the material defaults (`Opaque`, back culling, counter-clockwise, `depth` true), the main stage list and \"Die view\", with".
- **Replace** (Constraints): "then the texture and sampler, then the two buffers." with "then the textures and sampler, then the two buffers."
- **Add** (Mesh example, Acceptance): "- On a `FakeDevice` with a window attached, a frame has a pass clearing the view's texture to the *Tunables*' colour, with
  depth, that records one `drawIndexed(36)`, then the main passes: one with depth and one `drawIndexed(36)`, and one drawing 4 sprites. It sends no
  `Warning` or `Error`."
- **Add** (Tunables): "| View clear colour (alpha 1) | each 0 – 1 | (0.15, 0.15, 0.2) | |".

**Read first:** `example/mesh/mesh.{h,cpp}`, `example/mesh/main.cpp`, `example/tests/mesh_tests.cpp`, `example/support/matrix.h`.

**Touchpoints:**

| Path / symbol | Create / modify | Kind |
|---|---|---|
| `example/mesh/mesh.h`, `mesh.cpp`, `main.cpp` | modify | code |
| `example/tests/mesh_tests.cpp` | modify | code |
| `example/readme.md` | modify | code |

**Fixed:** the list's name, and the sizes and places above.
**Free:** where the configuration is built, provided `main.cpp` and the tests share it.
**Guardrails:**
- `destroy` works after a `create` that failed part-way, the two render targets included.

**Done when:**
- *Agent-checkable:* the criterion added above is covered by a test · CLAUDE.md's checks pass for the machine in use, existing tests each
  checking what they checked.
- *Human check:* run `example_mesh`: the die turns in the middle under the three sprites, as before, and a square at the lower right shows the same die
  turning in step, the right way up, seen from above and to one side, on a dark blue-grey ground, with smooth edges. Resize the window and see that the
  square keeps its size and place. Close it, and see that it printed nothing.

**Delegation:** Sonnet implementer, light review: one example's scene.
