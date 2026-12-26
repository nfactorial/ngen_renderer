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
- Photometric light units and exposure: light values are radiometric.
- Vertex layouts other than the one below.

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
- The vertex layout of every material is one interleaved binding 0 of stride 48: `position`
  (`R32G32B32Float`, offset 0, location 0), `normal` (`R32G32B32Float`, offset 12, location 1),
  `tangent` (`R32G32B32A32Float`, offset 24, location 2; xyz and the bitangent's sign in w) and
  `uv` (`R32G32Float`, offset 40, location 3).

## Modules and interfaces

### Shading interfaces  (ngen_renderer/shaders/material/shading.slang)

The Slang module every shading model and material imports: what a surface point offers a
material, and what a shading model provides.

**Interface:**
- `module shading;`, with `__exported import lighting;`, so a module that imports `shading` also
  sees the [Forward lighting](../lighting/lighting.md) spec's declarations.
- `public struct MaterialInput { public float3 worldPosition; public float3 worldNormal; public float4 worldTangent; public float2 uv; public float3 viewDirection; }`:
  the interpolated surface point, on the side being drawn; `worldNormal` is unit
  length, `worldTangent.w` is the bitangent's sign.
- `public interface IShadingModel { associatedtype Surface; static const uint kId; static const bool kDeferrable; public Surface evaluate(MaterialInput input); public float alphaOf(Surface surface); public float3 shade(Surface surface, MaterialInput input, LightSetData lights, float opacity); }`:
  `evaluate` gives the surface its material outputs at a point, `alphaOf` that surface's alpha, and
  `shade` its colour. `lights` is the mesh's light set, for `lighting`'s `sumLights`. `opacity`, from 0 to
  1, scales the light the surface scatters diffusely, and not what it reflects or emits; a model with no
  such split scales its whole colour. `Surface` is the struct its materials output, the model's pins; `kId`
  is the model's ID, from 0 to 15 because a G-buffer stores it in four stencil bits, and unique
  among the models a game links; `kDeferrable` is false when the model's surface cannot be stored
  in a G-buffer or the model does its own lighting, so it can only be drawn forward.

**Acceptance (build, linked as `Model`):**
- Unlit's `kId` is 0 and Standard's is 1, and both are deferrable, read from a model linked as
  `Model`. A shading model given by path that omits `Surface`, `kId` or `kDeferrable` fails the
  build.

### Unlit  (ngen_renderer/shaders/material/unlit.slang)

The shading model that outputs its material's colour scaled by its opacity, ignoring its light set.

**Interface:**
- `module unlit;`, importing `shading`.
- `public struct UnlitPins { public float3 color; public float alpha; }`
- `public interface IUnlitMaterial { public UnlitPins evaluate(MaterialInput input); }`
- `Surface` is `UnlitPins`, `kId` is 0 and `kDeferrable` is true.
- `evaluate` returns its material's pins, `alphaOf` their `alpha`, and `shade` ignores `lights` and
  returns `color × opacity`.

### Standard  (ngen_renderer/shaders/material/standard.slang)

The metallic-roughness shading model: a physically based BRDF over the mesh's lights, plus ambient
and emitted light.

**Interface:**
- `module standard;`, importing `shading`.
- `public struct StandardPins { public float3 albedo; public float alpha; public float3 normal; public float roughness; public float metalness; public float3 emissive; }`:
  `normal` is in tangent space, (0, 0, 1) for a flat surface; `roughness` and `metalness` are
  from 0 to 1.
- `public interface IStandardMaterial { public StandardPins evaluate(MaterialInput input); }`
- `Surface` is `StandardPins`, `kId` is 1 and `kDeferrable` is true.
- `evaluate` returns its material's pins, and `alphaOf` their `alpha`.
- `shade` returns `ambientLight() × albedo × opacity + sumLights(surface, worldPosition, lights) + emissive`,
  where `surface` is an `ILitSurface` built from the pins and the input as *Requirements* says.

**Requirements:**
- The shading normal n is `normalize(T·nₜ.x + B·nₜ.y + N·nₜ.z)`, where nₜ is the pins'
  `normal`, N and T are the input's `worldNormal` and `worldTangent.xyz`, and
  B = `cross(N, T) × worldTangent.w`. A pins normal of (0, 0, 1) gives n = N.
- Roughness r is the pins' `roughness` clamped to [0.045, 1], and α = r², because a smaller
  α makes a highlight too thin to show and overflows half precision.
- F0 = `lerp(float3(0.04), albedo, metalness)`; the diffuse colour c = albedo × (1 − metalness) × opacity.
- For one light, with l its `direction`, E its `radiance`, v the input's `viewDirection`,
  h = `normalize(l + v)`, NoL = `dot(n, l)`, NoV = `max(dot(n, v), 1e-4)`, NoH = `saturate(dot(n, h))`
  and LoH = `saturate(dot(l, h))`: `respond` is 0 when NoL ≤ 0, else
  (c / π + D × Vis × F) × E × NoL, where D = α² / (π × (NoH² × (α² − 1) + 1)²),
  Vis = 0.5 / (NoL × √(NoV² × (1 − α²) + α²) + NoV × √(NoL² × (1 − α²) + α²)) and
  F = F0 + (1 − F0) × (1 − LoH)⁵.
- Light values are radiometric: a light's radiance is used as it is, with no scale.

**Acceptance:**
- With opacity 1, albedo (1, 1, 1), metalness 0, roughness 1, a flat normal, black ambient and no emissive,
  a surface lit head on (l = n = v) by one directional light of radiance (π, π, π) shades to
  (1.01, 1.01, 1.01): diffuse 1 plus a specular of D × Vis × F × π = 0.01, with D = 1/π,
  Vis = 0.25 and F = 0.04. With an empty light set it shades to black; with ambient
  (0.2, 0.2, 0.2) and albedo (0.5, 0.25, 1) and no lights, to (0.1, 0.05, 0.2).
- The same head-on surface with opacity 0 and the light alone shades to (0.01, 0.01, 0.01): the specular
  stays.

### Mesh data  (ngen_renderer/shaders/material/mesh.slang)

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

### Forward shader  (ngen_renderer/shaders/material/forward.slang)

ngen's mesh shader: entry points `vertexMain` and `fragmentMain`, calling the linked shading
model.

**Requirements:**
- It reads a frame block (`[[vk::binding(0, 0)]]`, 16 bytes: `float4 rotation` holding
  (a, b, c, d)), the light pool (declared by `lighting`,
  `[[vk::binding(1, 0)]]`), a camera block (`[[vk::binding(0, 1)]]`, 144 bytes: `column_major
  float4x4 view`, `column_major float4x4 projection`, then `float4 position`) and the mesh's `world` and `lights`, read through
  `mesh`'s `meshData()`, with the vertex layout above. It declares no push constant of its own.
  Matrices are column-major and multiply column vectors, `mul(M, p)`.
- It declares three specialization constants: `alphaTest` (id 0, `uint`, default 0), `alphaCutoff`
  (id 1, `float`, default 0.5) and `alphaFades` (id 2, `bool`, default false). `alphaTest` 0 keeps every
  pixel, 1 discards below the cutoff, and 2 outputs coverage for alpha-to-coverage.
- `vertexMain` outputs the clip position `mul(projection, mul(view, mul(world, position)))`, with
  its (x, y) then rotated to (a·x + b·y, c·x + d·y); the world position;
  the world normal and the world tangent's xyz (each `mul(world, float4(v, 0))`, normalised;
  correct for worlds with uniform scale); the tangent's w; and the uv.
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

## Pending changes

### Standard shading values  [ready]

**Blocked by:** none
**Milestone:** [Standard to glTF](../../../README.md)

**Brief:** Tests check the Standard model's colours where the highlight's distribution, visibility and Fresnel terms, metalness
and several lights each matter, so later changes to the BRDF are checked against them. No shader changes.

**Changes:**
- **Add** (Standard, Acceptance): "- With opacity 1, no ambient, no emissive, v = (0, 0, 1) and N = (0, 0, 1), each of these shades as
  given, E being each light's radiance in every channel:
  - Albedo (1, 0.5, 0.25), metalness 1, roughness 0.5, a flat normal, l = (0, 0, 1), E = 0.2π: (0.8, 0.4, 0.2).
  - Albedo (0.5, 0.25, 1), metalness 0.25, roughness 0.5, a flat normal, l = (0.8, 0, 0.6), E = π: (0.263, 0.135, 0.518).
  - Albedo 0, metalness 0, roughness 1, the pins' normal and h both (0.96, 0, 0.28), so l = (0.5376, 0, −0.8432), E = 10π:
    (0.564, 0.564, 0.564), of which Fresnel's rise towards grazing angles is all but 0.1.
  - Albedo (1, 1, 1), metalness 0, roughness 1, a flat normal, two lights of l = (0, 0, 1) and E = 0.4π and a third of
    l = (0, 0, −1): (0.808, 0.808, 0.808)."

**Read first:** `ngen_renderer/shaders/material/standard.slang`, `ngen_renderer/tests/material_shading_tests.cpp`,
`ngen_renderer/tests/shaders/materials/standard_probe.slang`.

**Touchpoints:**

| Path / symbol | Create / modify | Kind |
|---|---|---|
| `ngen_renderer/tests/material_shading_tests.cpp` | modify | code |

**Fixed:** the expected values above, which come from the formulas in *Requirements*.
**Free:** how the cases are grouped into tests.
**Guardrails:** a value the shader does not give is reported with what it gave; neither the shader nor the expected value is
adjusted to agree.

**Done when:**
- *Agent-checkable:* each case is a `gpu` test within 2 of 255 · CLAUDE.md's checks pass for the machine in use, existing tests
  each checking what they checked · no file in `ngen_renderer/shaders/` changes.
- *Human check:* none: nothing drawn changes.

**Delegation:** Sonnet implementer, light review: tests only, with stated values.

### Dielectric reflectance and emissive strength  [ready]

**Blocked by:** [Materials](material.md) › `Standard shading values`
**Milestone:** [Standard to glTF](../../../README.md)

**Brief:** Standard's non-metals take their reflectance from an index of refraction and a specular weight and colour, and its
emissive colour has a strength, as glTF's `KHR_materials_ior`, `KHR_materials_specular` and `KHR_materials_emissive_strength`
define them. A material that sets none of them looks as it did.

**Changes:**
- **Replace** (Standard, Interface): "`public struct StandardPins { public float3 albedo; public float alpha; public float3 normal; public float roughness; public float metalness; public float3 emissive; }`:"
  with "`public struct StandardPins { public float3 albedo; public float alpha; public float3 normal; public float roughness; public float metalness; public float3 emissive; public float ior; public float specularWeight; public float3 specularColor; public float emissiveStrength; public __init(); }`:"
- **Replace** (Standard, Interface): "`roughness` and `metalness` are from 0 to 1." with "`roughness`, `metalness` and
  `specularWeight` are from 0 to 1, `ior` is at least 1, and `specularColor` and `emissiveStrength` are at least 0. `ior` and the
  specular pins shape a non-metal's reflection only. `__init` gives albedo (1, 1, 1), alpha 1, a flat normal, roughness 1,
  metalness 0, no emissive, `ior` 1.5, `specularWeight` 1, `specularColor` (1, 1, 1) and `emissiveStrength` 1, so a material sets
  only the pins it changes. It is written out, because Slang runs only a written `__init` for a bare `StandardPins pins;`: with
  member initialisers alone the pins are undefined."
- **Replace** (Standard, Interface): "sumLights(surface, worldPosition, lights) + emissive`," with
  "sumLights(surface, worldPosition, lights) + emissive × emissiveStrength`,".
- **Replace** (Standard, Requirements): "F0 = `lerp(float3(0.04), albedo, metalness)`; the diffuse colour" with "A non-metal's
  reflectance is `min(((ior − 1) / (ior + 1))² × specularColor, 1) × specularWeight`, 0.04 by default. F0 is the `lerp` from it to
  albedo by metalness, and F90 the `lerp` from `specularWeight` to 1 by metalness. The diffuse colour".
- **Replace** (Standard, Requirements): "F = F0 + (1 − F0) × (1 − LoH)⁵." with "F = F0 + (F90 − F0) × (1 − LoH)⁵."
- **Add** (Standard, Acceptance): "- With opacity 1, no ambient, roughness 0.5, a flat normal, one light head on (l = n = v) and
  every pin not named at its default:
  - Albedo 0, `ior` 3, radiance 0.5π: (0.5, 0.5, 0.5). `ior` 1 gives black.
  - Albedo 0, `ior` 3, `specularWeight` 0.5, `specularColor` (1, 0.5, 0.25), radiance π: (0.5, 0.25, 0.125).
  - Albedo 0, `ior` 3, `specularColor` (8, 1, 1), radiance 0.2π: (0.8, 0.2, 0.2), the red reflectance being held at 1.
  - Albedo (1, 0.5, 0.25), metalness 1, `ior` 3, `specularWeight` 0, `specularColor` 0, radiance 0.2π: (0.8, 0.4, 0.2), as with the
    defaults.
  - No light, `emissive` (0.2, 0.1, 0.05), `emissiveStrength` 4: (0.8, 0.4, 0.2), at opacity 0 too."
- **Add** (Standard, Acceptance): "- The grazing case above (pins' normal and h both (0.96, 0, 0.28)) with `specularWeight` 0.5
  shades to half: (0.282, 0.282, 0.282)."
- **Add** (Standard, Acceptance): "- A material that declares `StandardPins pins;` and sets only its albedo to (1, 1, 1), lit head on
  with radiance 0.9π, shades to (0.909, 0.909, 0.909)."

**Read first:** `ngen_renderer/shaders/material/standard.slang`, `ngen_renderer/tests/material_shading_tests.cpp`,
`ngen_renderer/tests/shaders/materials/standard_probe.slang`, `ngen_renderer/tests/CMakeLists.txt`.

**Touchpoints:**

| Path / symbol | Create / modify | Kind |
|---|---|---|
| `ngen_renderer/shaders/material/standard.slang` | modify | code |
| `ngen_renderer/tests/material_shading_tests.cpp` | modify | code |
| `ngen_renderer/tests/shaders/materials/standard_probe.slang` | modify | code |
| `ngen_renderer/tests/shaders/materials/standard_defaults.slang` | create | code |
| `ngen_renderer/tests/CMakeLists.txt` | modify | config |

**Fixed:** the pin names and defaults above. `standard_defaults.slang` opens with the `material` code pointer.
**Free:** the test parameters' layout.
**Guardrails:** the defaults live in `__init` alone, so no material repeats them. Every existing material source builds unedited.

**Done when:**
- *Agent-checkable:* every criterion above is a `gpu` test within 2 of 255 · CLAUDE.md's checks pass for the machine in use,
  existing tests each checking what they checked · no file under `example/` changes.
- *Human check:* run `example_mesh` and `example_materials`: both look as they did.

**Delegation:** Sonnet implementer, full review: a public interface every Standard material uses.

### 16-bit-safe Standard  [ready]

**Blocked by:** [Materials](material.md) › `Dielectric reflectance and emissive strength`
**Milestone:** [Standard to glTF](../../../README.md)

**Brief:** Standard's BRDF is written so its arithmetic would stay finite and accurate in 16-bit floats, while it is still compiled
at 32-bit. Only surfaces smoother than roughness 0.089 look different.

**Changes:**
- **Replace** (Standard, Requirements): "clamped to [0.045, 1], and α = r², because a smaller α makes a highlight too thin to show and
  overflows half precision." with "clamped to [0.089, 1], and α = r², because a smaller α² is below the smallest normal 16-bit float."
- **Replace** (Standard, Requirements): "(c / π + D × Vis × F) × E × NoL, where D = α² / (π × (NoH² × (α² − 1) + 1)²)," with
  "(c / π + S × F) × E × NoL, where S = min(D × Vis, 65504), D = k² / π, k = α / (|n × h|² + (NoH × α)²), which takes 1 − NoH² from the
  cross product because subtracting loses it at 16 bits,".
- **Add** (Standard, Requirements): "- `respond` and `shade` each return at most 65504, the largest 16-bit float, in every channel. The
  shader's types are 32-bit `float`."
- **Add** (Standard, Acceptance): "- Albedo 0, metalness 0, a flat normal and one light head on of radiance π / 200 shade to
  (0.797, 0.797, 0.797) at roughness 0 and at roughness 0.089."
- **Add** (Standard, Acceptance): "- `shade` gives 65504 in every channel, neither more nor infinity, for a white surface lit head on by
  one light of radiance 10⁶, by two of them, and for one with no light and an `emissive` of 1 at `emissiveStrength` 10⁶."

**Read first:** `ngen_renderer/shaders/material/standard.slang`, `ngen_renderer/tests/material_shading_tests.cpp`,
`ngen_renderer/tests/CMakeLists.txt` and `ngen_renderer/tests/shaders/probe/` (a test shader linked with a model).

**Touchpoints:**

| Path / symbol | Create / modify | Kind |
|---|---|---|
| `ngen_renderer/shaders/material/standard.slang` | modify | code |
| `ngen_renderer/tests/material_shading_tests.cpp` | modify | code |
| `ngen_renderer/tests/shaders/probe/` (a shader that scales `shade`'s result) | create | code |
| `ngen_renderer/tests/CMakeLists.txt` | modify | config |

**Fixed:** the limits and formulas above. A created shader opens with the `material` code pointer.
**Free:** how a test reads a value above 1. The test image holds 0 to 1, so a probe linked in place of `forward.slang` can output
`shade`'s result divided by 131008, where 65504 reads as 0.5.
**Guardrails:** S is limited before it is multiplied by F, so an infinite S times an F of 0 cannot arise.

**Done when:**
- *Agent-checkable:* every criterion above is a `gpu` test, the first within 2 of 255 · CLAUDE.md's checks pass for the machine in
  use, existing tests each checking what they checked · `standard.slang` declares no 16-bit type.
- *Human check:* run `example_mesh`, `example_materials` and `example_instances`: they look as they did.

**Delegation:** Sonnet implementer, full review: numerical code every Standard material uses.

### Second UV set  [ready]

**Blocked by:** [Material store](../material_store/material_store.md), [Renderer](../renderer.md), [Example application](../../../examples/example.md)
**Milestone:** [Standard to glTF](../../../README.md)

**Brief:** A mesh's vertices hold one UV set or two, in one vertex buffer either way: 48 bytes a vertex, or 56. A material is made for
one of the two layouts, a mesh item says which its vertices have, and `render` refuses a pair that disagrees. Materials read the
sets as `uv0` and `uv1`; `uv` is renamed `uv0`.

**Changes:**
- **Replace** (Scope, Out): "Vertex layouts other than the one below." with "Vertex layouts other than the two below."
- **Replace** (Constraints): "The vertex layout of every material is one interleaved binding 0 of stride 48:" with "A mesh's vertices
  are one interleaved binding 0, in one of two layouts. With one UV set the stride is 48:"
- **Replace** (Constraints): "`uv` (`R32G32Float`, offset 40, location 3)." with "`uv0` (`R32G32Float`, offset 40, location 3). With two
  the stride is 56, `uv1` (`R32G32Float`, offset 48, location 4) following the same fields. With one, location 4 reads `uv0`'s bytes
  (offset 40), so the same SPIR-V serves both layouts and `uv1` equals `uv0`."
- **Replace** (Shading interfaces, Interface): "public float2 uv;" with "public float2 uv0; public float2 uv1;".
- **Replace** (Shading interfaces, Interface): "`worldTangent.w` is the bitangent's sign." with "`worldTangent.w` is the bitangent's sign;
  `uv1` is the mesh's second UV set, or `uv0` when it has one."
- **Replace** (Forward shader, Requirements): "with the vertex layout above." with "with the vertex inputs above, at locations 0 to 4."
- **Replace** (Forward shader, Requirements): "the tangent's w; and the uv." with "the tangent's w; and `uv0` and `uv1`."
- **Add** (Material store › MaterialStore, Interface, before `MaterialDescription`): "- `enum class VertexLayout { OneUvSet, TwoUvSets }`:
  which of the [Materials](../material/material.md) spec's two vertex layouts a mesh's vertices have."
- **Replace** (Material store › MaterialStore, Interface): "bool depthTest = true; std::optional<bool> depthWrite; }`:" with
  "bool depthTest = true; std::optional<bool> depthWrite; VertexLayout vertexLayout = VertexLayout::OneUvSet; }`:"
- **Add** (Material store › MaterialStore, Interface, end of the `MaterialDescription` item): "`vertexLayout` is the layout of the meshes
  it is drawn on, whether or not it reads the second set."
- **Replace** (Material store › MaterialStore, Interface): "`struct MaterialBinding { rhi::PipelineHandle pipeline; rhi::BindGroupHandle group; }`: `group`
  is null for a material with no parameters and no resources." with "`struct MaterialBinding { rhi::PipelineHandle pipeline; rhi::BindGroupHandle group; VertexLayout vertexLayout = VertexLayout::OneUvSet; }`:
  `group` is null for a material with no parameters and no resources; `vertexLayout` is the material's, an instance's being its base's."
- **Replace** (Material store › MaterialStore, Requirements): "the [Materials](../material/material.md) spec's vertex layout," with "the
  [Materials](../material/material.md) spec's vertex layout that `vertexLayout` names,".
- **Replace** (Material store › MaterialStore, Acceptance): "one binding `{0, 48}`, the four attributes of the vertex layout," with "one
  binding `{0, 48}`, five attributes, those at locations 3 and 4 both `R32G32Float` at offset 40,".
- **Add** (Material store › MaterialStore, Acceptance): "- With `vertexLayout` `TwoUvSets` the pipeline has one binding `{0, 56}`, and its
  attributes at locations 3 and 4 are at offsets 40 and 48. `find` gives `TwoUvSets` for that material and for an instance of it."
- **Add** (Material store › MaterialStore, Acceptance on the image read back): "- An `Unlit` material whose colour is
  (`uv0.x`, `uv1.x`, `uv1.y`), drawn on vertices whose second set differs from the first, shows both sets with `TwoUvSets`, and
  (`uv0.x`, `uv0.x`, `uv0.y`) on 48-byte vertices with `OneUvSet`."
- **Replace** (Renderer › RenderList, Interface): "Matrix4 world{}; LightSet lights{}; }`, `MaterialHandle` being" with
  "Matrix4 world{}; LightSet lights{}; VertexLayout vertexLayout = VertexLayout::OneUvSet; }`, `MaterialHandle` and `VertexLayout` being".
- **Add** (Renderer › RenderList, Interface, end of the `MeshItem` item): "`vertexLayout` is the layout of the vertices in its buffer."
- **Replace** (Renderer › Renderer, Requirements): "and its material is live in the renderer's store, and `packLightSet`" with "its
  material is live in the renderer's store and has the item's `vertexLayout`, and `packLightSet`".
- **Add** (Renderer › Renderer, Acceptance): "- A mesh item of `TwoUvSets` whose material has `OneUvSet`, and the reverse, each make `render`
  return `InvalidArgument` naming mesh item 0 and `vertexLayout`, and begin no frame. A pair of `TwoUvSets` is drawn, with one
  `bindVertexBuffer`."
- **Replace** (Example application › Constraints): "(stride 48: position, normal, tangent, uv)" with "(stride 48: position, normal, tangent, uv0)".
- **Replace** (Example application › Constraints): "with w = 1, and uv (0, 0)," with "with w = 1, and uv0 (0, 0),".
- **Replace** (Example application › Example support, Interface): "`Vertex`, the materials' vertex layout," with "`Vertex`, the materials'
  vertex layout with one UV set,".
- **Replace** (Example application › Materials example, Requirements): "the distance of `uv` from" with "the distance of `uv0` from".
- **Replace** (Example application › Materials example, Requirements): "checkerboard over `uv` whose" with "checkerboard over `uv0` whose".
- **Replace** (Example application › Materials example, Requirements): "`uv` (0, 0) at its bottom-left" with "`uv0` (0, 0) at its bottom-left".
- **Replace** (Example application › Instances example, Requirements): "the pattern's rgb at `uv`," with "the pattern's rgb at `uv0`,".

**Read first:** `ngen_renderer/shaders/material/forward.slang`, `ngen_renderer/source/material.cpp`,
`ngen_renderer/source/frame_steps.cpp` (`checkList`), `ngen_renderer/tests/material_shading_tests.cpp`,
`ngen_renderer/tests/material_draw.h`, `example/support/geometry.h`.

**Touchpoints:**

| Path / symbol | Create / modify | Kind |
|---|---|---|
| `ngen_renderer/shaders/material/shading.slang`, `forward.slang` | modify | code |
| `ngen_renderer/include/ngen/renderer/material.h`, `ngen_renderer/source/material.cpp` | modify | code |
| `ngen_renderer/include/ngen/renderer/render_list.h`, `ngen_renderer/source/frame_steps.cpp` | modify | code |
| `ngen_renderer/tests/` (creation, instance, mesh item, shading and Vulkan tests, `material_draw.h`, the test shaders reading `uv`) | modify | code |
| a test material reading both sets, in `ngen_renderer/tests/shaders/materials/`, with its `CMakeLists.txt` rule | create | code |
| `example/support/geometry.h`, `geometry.cpp` (`Vertex::uv0`) | modify | code |
| `example/materials/tile_material.slang`, `example/instances/cube_material.slang` | modify | code |

**Fixed:** the names `VertexLayout`, `OneUvSet`, `TwoUvSets`, `vertexLayout`, `uv0` and `uv1`; the new fields come last in their structs.
A created shader opens with the `material` code pointer.
**Free:** how the attributes are built for each layout.
**Guardrails:**
- A mesh binds one vertex buffer in either layout, and one with a single UV set stays at 48 bytes a vertex.
- A pipeline a test describes itself gives location 4 too, because the vertex shader always reads it.
- A sprite's `uv` keeps its name: it is not a mesh's.

**Done when:**
- *Agent-checkable:* every criterion above is covered by a test, those that read an image within 2 of 255 · CLAUDE.md's checks pass for
  the machine in use, and the Android APK builds, existing tests each checking what they checked · no Slang file reads
  `input.uv` but the sprite shader.
- *Human check:* run `example_mesh`, `example_materials` and `example_instances`: they look as they did.

**Delegation:** Sonnet implementer, full review: a data format and public interfaces across three things.
