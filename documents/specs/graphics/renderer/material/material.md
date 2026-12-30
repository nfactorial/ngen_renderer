# Materials — Spec

> - **Template:** v1 · **ID:** material
> - **Status:** built
> - **Blocked by:** [Forward lighting](../lighting/lighting.md)
> - **Background (not needed to build):** Feature: [Renderer](../README.md) · Design: [renderer](../../../../design/renderer.md) · Technical: [renderer](../../../../technical/renderer.md) · Inputs: none

## Goal

A material says how a surface looks: a Slang function that outputs the inputs ("pins") its
shading model takes. A shading model turns those pins into a colour. ngen ships two shading
models, Unlit and Standard (metallic-roughness), and games add their own models and materials
beside them through the same interface. A material and its shading model are combined with ngen's
forward shader into one program, a mesh's vertex and fragment shaders.

## Scope

**In:**
- The Slang interfaces for shading models and materials, the built-in Unlit and Standard
  models, the module holding a mesh's per-draw data, and ngen's forward shader.
- How a material declares its parameters.

**Out (non-goals):**
- Lit shading for Unlit: it shades without lights.
- Tone mapping.
- Vertex layouts other than the two below.

## Constraints and key decisions

- A material and its shading model are combined by Slang's link-time specialisation: the forward
  shader declares `extern struct Model : IShadingModel;`, a shading model module declares
  `extern struct Material : I<Model>Material;` and ends with
  `export struct Model : IShadingModel = <its type>;`, and a material module ends with
  `export struct Material : I<Model>Material = <its type>;`. Each module is compiled to a
  `.slang-module` on its own and they are linked with the forward shader, because compiling them
  as sources in one `slangc` call is one unit and their declarations conflict.
- Each shading model owns its pins and the material interface that outputs them: a material is
  written for one shading model. A game adds a shading model by writing a module of that shape;
  built-in models are not replaced in place. A shading model's material interface returns the
  model's `Surface` from `evaluate`; the link does not check that it does. ngen's models take IDs
  0 and 1; a game's models take 2 to 15.
- A mesh's vertices are one interleaved binding 0, in one of two layouts. With one UV set the stride is 48: `position`
  (`R32G32B32Float`, offset 0, location 0), `normal` (`R32G32B32Float`, offset 12, location 1),
  `tangent` (`R32G32B32A32Float`, offset 24, location 2; xyz and the bitangent's sign in w) and
  `uv0` (`R32G32Float`, offset 40, location 3). With two the stride is 56, `uv1` (`R32G32Float`, offset 48,
  location 4) following the same fields. With one, location 4 reads `uv0`'s bytes (offset 40), so the same SPIR-V serves
  both layouts and `uv1` equals `uv0`.

## Modules and interfaces

### Shading interfaces  (graphics/renderer/shaders/material/shading.slang)

The Slang module every shading model and material imports: what a surface point offers a
material, and what a shading model provides.

**Interface:**
- `module shading;`, with `__exported import lighting;`, so a module that imports `shading` also
  sees the [Forward lighting](../lighting/lighting.md) spec's declarations.
- `public struct MaterialInput { public float3 worldPosition; public float3 worldNormal; public float4 worldTangent; public float2 uv0; public float2 uv1; public float3 viewDirection; }`:
  the interpolated surface point, on the side being drawn; `worldNormal` is unit
  length, `worldTangent.w` is the bitangent's sign; `uv1` is the mesh's second UV set, or `uv0` when it has one.
- `public interface IShadingModel { associatedtype Surface; static const uint kId; static const bool kDeferrable; public Surface evaluate(MaterialInput input); public float alphaOf(Surface surface); public float3 shade(Surface surface, MaterialInput input, LightSetData lights, float opacity); }`:
  `evaluate` gives the surface its material outputs at a point, `alphaOf` that surface's alpha, and
  `shade` its colour, scaled by the view's exposure: what `sumLights` and `ambientLight` give is scaled already,
  and a model multiplies any other light it adds by `lighting`'s `exposure()`. `lights` is the mesh's light set,
  for `lighting`'s `sumLights`. `opacity`, from 0 to 1, scales the light the surface scatters diffusely, and not what it reflects or emits; a model with no
  such split scales its whole colour. `Surface` is the struct its materials output, the model's pins; `kId`
  is the model's ID, from 0 to 15 because a G-buffer stores it in four stencil bits, and unique
  among the models a game links; `kDeferrable` is false when the model's surface cannot be stored
  in a G-buffer or the model does its own lighting, so it can only be drawn forward.

**Acceptance (build, linked as `Model`):**
- Unlit's `kId` is 0 and Standard's is 1, and both are deferrable, read from a model linked as
  `Model`. A shading model given by path that omits `Surface`, `kId` or `kDeferrable` fails the
  build.

### Unlit  (graphics/renderer/shaders/material/unlit.slang)

The shading model that outputs its material's colour, a luminance in nits, scaled by its opacity and the view's
exposure, ignoring its light set. A material whose colour is to look the same at any exposure divides it by
`exposure()`.

**Interface:**
- `module unlit;`, importing `shading`.
- `public struct UnlitPins { public float3 color; public float alpha; }`
- `public interface IUnlitMaterial { public UnlitPins evaluate(MaterialInput input); }`
- `Surface` is `UnlitPins`, `kId` is 0 and `kDeferrable` is true.
- `evaluate` returns its material's pins, `alphaOf` their `alpha`, and `shade` ignores `lights` and
  returns `color × opacity × exposure()`.

**Acceptance:**
- With exposure 0.5 and opacity 1, colour (0.8, 0.4, 0.2) shades to (0.4, 0.2, 0.1), and divided by `exposure()`
  in the material, to (0.8, 0.4, 0.2).

### Standard  (graphics/renderer/shaders/material/standard.slang)

The metallic-roughness shading model: a physically based BRDF over the mesh's lights, plus ambient
and emitted light.

**Interface:**
- `module standard;`, importing `shading`.
- `public struct StandardPins { public float3 albedo; public float alpha; public float3 normal; public float roughness; public float metalness; public float3 emissive; public float ior; public float specularWeight; public float3 specularColor; public float emissiveStrength; public __init(); }`:
  `normal` is in tangent space, (0, 0, 1) for a flat surface; `roughness`, `metalness` and
  `specularWeight` are from 0 to 1, `ior` is at least 1, and `specularColor` and `emissiveStrength` are at least 0. `ior` and the
  specular pins shape a non-metal's reflection only. `__init` gives albedo (1, 1, 1), alpha 1, a flat normal, roughness 1,
  metalness 0, no emissive, `ior` 1.5, `specularWeight` 1, `specularColor` (1, 1, 1) and `emissiveStrength` 1, so a material sets
  only the pins it changes. It is written out, because Slang runs only a written `__init` for a bare `StandardPins pins;`: with
  member initialisers alone the pins are undefined.
- `public interface IStandardMaterial { public StandardPins evaluate(MaterialInput input); }`
- `Surface` is `StandardPins`, `kId` is 1 and `kDeferrable` is true.
- `evaluate` returns its material's pins, and `alphaOf` their `alpha`.
- `shade` returns `ambientLight() × albedo × opacity + sumLights(surface, worldPosition, lights) + emissive × emissiveStrength × exposure()`,
  where `surface` is an `ILitSurface` built from the pins and the input as *Requirements* says.

**Requirements:**
- The shading normal n is `normalize(T·nₜ.x + B·nₜ.y + N·nₜ.z)`, where nₜ is the pins'
  `normal`, N and T are the input's `worldNormal` and `worldTangent.xyz`, and
  B = `cross(N, T) × worldTangent.w`. A pins normal of (0, 0, 1) gives n = N.
- Roughness r is the pins' `roughness` clamped to [0.089, 1], and α = r², because a smaller
  α² is below the smallest normal 16-bit float.
- A non-metal's reflectance is `min(((ior − 1) / (ior + 1))² × specularColor, 1) × specularWeight`, 0.04 by default.
  F0 is the `lerp` from it to albedo by metalness, and F90 the `lerp` from `specularWeight` to 1 by metalness. The diffuse
  colour c = albedo × (1 − metalness) × opacity.
- For one light, with l its `direction`, E its `radiance`, v the input's `viewDirection`,
  h = `normalize(l + v)`, NoL = `dot(n, l)`, NoV = `max(dot(n, v), 1e-4)`, NoH = `saturate(dot(n, h))`
  and LoH = `saturate(dot(l, h))`: `respond` is 0 when NoL ≤ 0, else
  (c / π + S × F) × E × NoL, where S = min(D × Vis, 65504), D = k² / π, k = α / (s + (NoH × α)²), where s is
  |n × h|² when n·h > 0, which takes 1 − NoH² from the cross product because subtracting loses it at 16 bits, and 1
  otherwise,
  Vis = 0.5 / (NoL × √(NoV² × (1 − α²) + α²) + NoV × √(NoL² × (1 − α²) + α²)) and
  F = F0 + (F90 − F0) × (1 − LoH)⁵.
- `respond` and `shade` each return at most 65504, the largest 16-bit float, in every channel. The
  shader's types are 32-bit `float`.
- `emissive × emissiveStrength` is a luminance in nits. A light's `radiance` is used as it is, its exposure being
  in it.

**Acceptance (at exposure 1 unless one is given):**
- With opacity 1, albedo (1, 1, 1), metalness 0, roughness 1, a flat normal, black ambient and no emissive,
  a surface lit head on (l = n = v) by one directional light of radiance (π, π, π) shades to
  (1.01, 1.01, 1.01): diffuse 1 plus a specular of D × Vis × F × π = 0.01, with D = 1/π,
  Vis = 0.25 and F = 0.04. With an empty light set it shades to black; with ambient
  (0.2, 0.2, 0.2) and albedo (0.5, 0.25, 1) and no lights, to (0.1, 0.05, 0.2).
- The same head-on surface with opacity 0 and the light alone shades to (0.01, 0.01, 0.01): the specular
  stays.
- With opacity 1, no ambient, no emissive, v = (0, 0, 1) and N = (0, 0, 1), each of these shades as
  given, E being each light's radiance in every channel:
  - Albedo (1, 0.5, 0.25), metalness 1, roughness 0.5, a flat normal, l = (0, 0, 1), E = 0.2π: (0.8, 0.4, 0.2).
  - Albedo (0.5, 0.25, 1), metalness 0.25, roughness 0.5, a flat normal, l = (0.8, 0, 0.6), E = π: (0.263, 0.135, 0.518).
  - Albedo 0, metalness 0, roughness 1, the pins' normal and h both (0.96, 0, 0.28), so l = (0.5376, 0, −0.8432), E = 10π:
    (0.564, 0.564, 0.564), of which Fresnel's rise towards grazing angles is all but 0.1.
  - Albedo (1, 1, 1), metalness 0, roughness 1, a flat normal, two lights of l = (0, 0, 1) and E = 0.4π and a third of
    l = (0, 0, −1): (0.808, 0.808, 0.808).
- With opacity 1, no ambient, roughness 0.5, a flat normal, one light head on (l = n = v) and
  every pin not named at its default:
  - Albedo 0, `ior` 3, radiance 0.5π: (0.5, 0.5, 0.5). `ior` 1 gives black.
  - Albedo 0, `ior` 3, `specularWeight` 0.5, `specularColor` (1, 0.5, 0.25), radiance π: (0.5, 0.25, 0.125).
  - Albedo 0, `ior` 3, `specularColor` (8, 1, 1), radiance 0.2π: (0.8, 0.2, 0.2), the red reflectance being held at 1.
  - Albedo (1, 0.5, 0.25), metalness 1, `ior` 3, `specularWeight` 0, `specularColor` 0, radiance 0.2π: (0.8, 0.4, 0.2), as with the
    defaults.
  - No light, `emissive` (0.2, 0.1, 0.05), `emissiveStrength` 4: (0.8, 0.4, 0.2), at opacity 0 too.
- The grazing case above (pins' normal and h both (0.96, 0, 0.28)) with `specularWeight` 0.5
  shades to half: (0.282, 0.282, 0.282).
- A material that declares `StandardPins pins;` and sets only its albedo to (1, 1, 1), lit head on
  with radiance 0.9π, shades to (0.909, 0.909, 0.909).
- Albedo 0, metalness 0, a flat normal and one light head on of radiance π / 200 shade to
  (0.797, 0.797, 0.797) at roughness 0 and at roughness 0.089.
- `shade` gives 65504 in every channel, neither more nor infinity, for a white surface lit head on by
  one light of radiance 10⁶, by two of them, and for one with no light and an `emissive` of 1 at `emissiveStrength` 10⁶.
- With opacity 1, albedo 0, metalness 0, roughness 1, no ambient, no emissive, v = (0, 0, 1) and N = (0, 0, 1), a pins'
  normal turned from the viewer puts h below the surface, where D stays 1 / π: with the pins' normal (0.28, 0, −0.96),
  l = (1, 0, 0) and E = 20π, the surface shades to (0.421, 0.421, 0.421); with the pins' normal (0.766, 0, −0.643),
  l = (−0.342, 0, −0.940) and E = π, to (0.205, 0.205, 0.205).
- The first head-on surface above, lit by a directional light of 100,000 lux at `exposureOf(15)`, shades to
  (0.818, 0.818, 0.818). With exposure 0.5 and no light, `emissive` (0.2, 0.1, 0.05) at `emissiveStrength` 4 shades
  to (0.4, 0.2, 0.1), and ambient (0.4, 0.4, 0.4) on albedo (0.5, 0.25, 1) to (0.1, 0.05, 0.2).

### Mesh data  (graphics/renderer/shaders/material/mesh.slang)

The Slang module that holds a mesh's per-draw data: its world transform and its light set.

**Interface:**
- `module mesh;`, importing `lighting` for `LightSetData`.
- `public struct MeshData { public column_major float4x4 world; public LightSetData lights; }`:
  112 bytes, `world` at offset 0 and `lights` at 64.
- `public MeshData meshData()`: the current draw's data.

**Requirements:**
- The data is the mesh's push constants (`[[vk::push_constant]]`, 112 bytes), declared in this
  module only, as the variable `meshConstants`, and read only through `meshData`. The size is
  frozen at 112 bytes, because every material's pipeline is made with a push-constant size of 112.

**Acceptance (build, a linked material):**
- A linked test material's SPIR-V declares exactly one push-constant block, of 112 bytes, holding
  `world` at offset 0 and `lights` at 64, and `forward.slang` declares no push constant of its
  own.

### Forward shader  (graphics/renderer/shaders/material/forward.slang)

ngen's mesh shader: entry points `vertexMain` and `fragmentMain`, calling the linked shading
model.

**Requirements:**
- It reads a frame block (`[[vk::binding(0, 0)]]`, 16 bytes: `float4 rotation` holding
  (a, b, c, d)), the light pool (declared by `lighting`,
  `[[vk::binding(1, 0)]]`), a camera block (`[[vk::binding(0, 1)]]`, 144 bytes: `column_major
  float4x4 view`, `column_major float4x4 projection`, then `float4 position`) and the mesh's `world` and `lights`, read through
  `mesh`'s `meshData()`, with the vertex inputs above, at locations 0 to 4. It declares no push constant of its own.
  Matrices are column-major and multiply column vectors, `mul(M, p)`.
- It declares three specialization constants: `alphaTest` (id 0, `uint`, default 0), `alphaCutoff`
  (id 1, `float`, default 0.5) and `alphaFades` (id 2, `bool`, default false). `alphaTest` 0 keeps every
  pixel, 1 discards below the cutoff, and 2 outputs coverage for alpha-to-coverage.
- `vertexMain` outputs the clip position `mul(projection, mul(view, mul(world, position)))`, with
  its (x, y) then rotated to (a·x + b·y, c·x + d·y); the world position;
  the world normal and the world tangent's xyz (each `mul(world, float4(v, 0))`, normalised;
  correct for worlds with uniform scale); the tangent's w; and `uv0` and `uv1`.
- `fragmentMain` builds a `MaterialInput` from them, normalising the interpolated normal and
  tangent, with `viewDirection` the unit vector from the world position to the camera's position
  (the unit normal when they coincide). On a back face (`SV_IsFrontFace` false) it then negates
  `worldNormal` and all four components of `worldTangent`, which reverses the shading normal exactly, and
  leaves `viewDirection` as it is, so where the camera is at a back face's point it stays the front
  normal. With a `Model` instance it takes the surface s = `evaluate(input)` and a = `alphaOf(s)`, takes
  `fwidth(a)` on every path, before any discard, because a discarded pixel gives its neighbours no
  derivative, and:
  - `alphaTest` 1: discards the pixel when a < `alphaCutoff`.
  - `alphaTest` 2: takes the coverage k = `saturate((a − alphaCutoff) / max(fwidth(a), 1e-4) + 0.5)`, and
    discards the pixel when k is 0.
  - It returns `float4(shade(s, input, lights, o), w)`, where o is a with `alphaFades` and 1 without, and
    w is k with `alphaTest` 2 and o otherwise. The discards come before `shade`.
- A material declares its parameters, values and resources alike, as the fields of one struct `P`
  in `[[vk::binding(0, 2)]] ParameterBlock<P>`, and declares no other bound global. Slang puts the
  block's values, when it has any, in a uniform buffer at binding 0, and its resources after it in
  declaration order, one binding for each field, an array included. A `ParameterBlock` of something
  other than a struct (`ParameterBlock<Texture2D>`) is one field, named as the block is.
- A block's resources are ones shaders read: textures of any dimension and their array forms, samplers,
  storage buffers (`StructuredBuffer`, `ByteAddressBuffer`), texel buffers (`Buffer`) and fixed-size arrays
  of these, each a field of `P` itself.
- A material indexes an array with a value that is the same for the whole draw. A device indexes textures and
  samplers so only where it has `shaderSampledImageArrayDynamicIndexing`, and storage buffers only where it
  has `shaderStorageBufferArrayDynamicIndexing`; texel buffers are indexed with constants alone.

**Acceptance (build, a linked material):**
- A linked test material's SPIR-V declares specialization constants of ids 0, 1 and 2, with the defaults
  0, 0.5 and false, and no other.
- The test material of each built-in model, and of a game model whose `alphaOf` returns 1, is valid
  SPIR-V 1.3 for Vulkan 1.1.
