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
  the interpolated surface point; `worldNormal` is unit length, `worldTangent.w` is the
  bitangent's sign.
- `public interface IShadingModel { associatedtype Surface; static const uint kId; static const bool kDeferrable; public float4 shade(MaterialInput input, LightSetData lights); }`:
  `shade` gives the colour and alpha of a surface point, and `lights` is the mesh's light set, for
  `lighting`'s `sumLights`. `Surface` is the struct its materials output, the model's pins; `kId`
  is the model's ID, from 0 to 15 because a G-buffer stores it in four stencil bits, and unique
  among the models a game links; `kDeferrable` is false when the model's surface cannot be stored
  in a G-buffer or the model does its own lighting, so it can only be drawn forward.

**Acceptance (build, linked as `Model`):**
- Unlit's `kId` is 0 and Standard's is 1, and both are deferrable, read from a model linked as
  `Model`. A shading model given by path that omits `Surface`, `kId` or `kDeferrable` fails the
  build.

### Unlit  (ngen_renderer/shaders/material/unlit.slang)

The shading model that outputs its material's colour as it is.

**Interface:**
- `module unlit;`, importing `shading`.
- `public struct UnlitPins { public float3 color; public float alpha; }`
- `public interface IUnlitMaterial { public UnlitPins evaluate(MaterialInput input); }`
- `Surface` is `UnlitPins`, `kId` is 0 and `kDeferrable` is true.
- `shade` ignores `lights` and returns `float4(color, alpha)`.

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
- `shade` returns `float4(ambientLight() × albedo + sumLights(surface, worldPosition, lights) + emissive, alpha)`,
  where `surface` is an `ILitSurface` built from the pins and the input as *Requirements* says.

**Requirements:**
- The shading normal n is `normalize(T·nₜ.x + B·nₜ.y + N·nₜ.z)`, where nₜ is the pins'
  `normal`, N and T are the input's `worldNormal` and `worldTangent.xyz`, and
  B = `cross(N, T) × worldTangent.w`. A pins normal of (0, 0, 1) gives n = N.
- Roughness r is the pins' `roughness` clamped to [0.045, 1], and α = r², because a smaller
  α makes a highlight too thin to show and overflows half precision.
- F0 = `lerp(float3(0.04), albedo, metalness)`; the diffuse colour c = albedo × (1 − metalness).
- For one light, with l its `direction`, E its `radiance`, v the input's `viewDirection`,
  h = `normalize(l + v)`, NoL = `dot(n, l)`, NoV = `max(dot(n, v), 1e-4)`, NoH = `saturate(dot(n, h))`
  and LoH = `saturate(dot(l, h))`: `respond` is 0 when NoL ≤ 0, else
  (c / π + D × Vis × F) × E × NoL, where D = α² / (π × (NoH² × (α² − 1) + 1)²),
  Vis = 0.5 / (NoL × √(NoV² × (1 − α²) + α²) + NoV × √(NoL² × (1 − α²) + α²)) and
  F = F0 + (1 − F0) × (1 − LoH)⁵.
- Light values are radiometric: a light's radiance is used as it is, with no scale.

**Acceptance:**
- With albedo (1, 1, 1), metalness 0, roughness 1, a flat normal, black ambient and no emissive,
  a surface lit head on (l = n = v) by one directional light of radiance (π, π, π) shades to
  (1.01, 1.01, 1.01): diffuse 1 plus a specular of D × Vis × F × π = 0.01, with D = 1/π,
  Vis = 0.25 and F = 0.04. With an empty light set it shades to black; with ambient
  (0.2, 0.2, 0.2) and albedo (0.5, 0.25, 1) and no lights, to (0.1, 0.05, 0.2).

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
- `vertexMain` outputs the clip position `mul(projection, mul(view, mul(world, position)))`, with
  its (x, y) then rotated to (a·x + b·y, c·x + d·y); the world position;
  the world normal and the world tangent's xyz (each `mul(world, float4(v, 0))`, normalised;
  correct for worlds with uniform scale); the tangent's w; and the uv.
- `fragmentMain` builds a `MaterialInput` from them, normalising the interpolated normal and
  tangent, with `viewDirection` the unit vector from the world position to the camera's position
  (the unit normal when they coincide), and returns `shade(input, lights)` of a `Model` instance.
- A material declares its parameters, values and resources alike, as the fields of one struct `P`
  in `[[vk::binding(0, 2)]] ParameterBlock<P>`, and declares no other bound global. Slang puts the
  block's values, when it has any, in a uniform buffer at binding 0, and its resources after it in
  declaration order: texture i and its sampler are the block's `Texture2D` and `SamplerState`
  fields, at bindings 1 + 2i and 2 + 2i when the block has values, and 2i and 1 + 2i when it has
  none.

## Pending changes

### Surface before shading  [ready]

**Blocked by:** [Material build](../material_build/material_build.md)
**Milestone:** [Material pipelines](../../../README.md)

**Brief:** A shading model gives a point's surface, that surface's alpha, and its colour in separate
steps, so the forward shader can act between them. It cuts away masked pixels before lighting them,
fades transparent ones, and turns normals towards the viewer on back faces. Three specialization
constants choose the behaviour, so one SPIR-V serves every blend mode; their defaults draw opaque.

**Changes:**
- **Replace** (Shading interfaces, Interface): "`public interface IShadingModel { associatedtype Surface; static const uint kId; static const bool kDeferrable; public float4 shade(MaterialInput input, LightSetData lights); }`:
  `shade` gives the colour and alpha of a surface point, and `lights` is the mesh's light set, for
  `lighting`'s `sumLights`." with "`public interface IShadingModel { associatedtype Surface; static const uint kId; static const bool kDeferrable; public Surface evaluate(MaterialInput input); public float alphaOf(Surface surface); public float3 shade(Surface surface, MaterialInput input, LightSetData lights, float opacity); }`:
  `evaluate` gives the surface its material outputs at a point, `alphaOf` that surface's alpha, and
  `shade` its colour. `lights` is the mesh's light set, for `lighting`'s `sumLights`. `opacity`, from 0 to
  1, scales the light the surface scatters diffusely, and not what it reflects or emits; a model with no
  such split scales its whole colour."
- **Replace** (Shading interfaces, Interface): "the interpolated surface point; `worldNormal` is unit length, `worldTangent.w` is the
  bitangent's sign." with "the interpolated surface point, on the side being drawn; `worldNormal` is unit
  length, `worldTangent.w` is the bitangent's sign."
- **Replace** (Unlit, Interface): "- `shade` ignores `lights` and returns `float4(color, alpha)`." with
  "- `evaluate` returns its material's pins, `alphaOf` their `alpha`, and `shade` ignores `lights` and
  returns `color × opacity`."
- **Replace** (Standard, Interface): "- `shade` returns `float4(ambientLight() × albedo + sumLights(surface, worldPosition, lights) + emissive, alpha)`,"
  with "- `evaluate` returns its material's pins, and `alphaOf` their `alpha`.
  - `shade` returns `ambientLight() × albedo × opacity + sumLights(surface, worldPosition, lights) + emissive`,"
  (two items of the list)
- **Replace** (Standard, Requirements): "the diffuse colour c = albedo × (1 − metalness)." with "the diffuse
  colour c = albedo × (1 − metalness) × opacity."
- **Replace** (Standard, Acceptance): "- With albedo (1, 1, 1), metalness 0," with "- With opacity 1, albedo
  (1, 1, 1), metalness 0,"
- **Add** (Standard, Acceptance): "- The same head-on surface with opacity 0 and the light alone shades to
  (0.01, 0.01, 0.01): the specular stays."
- **Add** (Forward shader, Requirements, before the item beginning "`vertexMain` outputs"): "- It declares
  three specialization constants: `alphaTest` (id 0, `uint`, default 0), `alphaCutoff` (id 1, `float`,
  default 0.5) and `alphaFades` (id 2, `bool`, default false). `alphaTest` 0 keeps every pixel, 1 discards
  below the cutoff, and 2 outputs coverage for alpha-to-coverage."
- **Replace** (Forward shader, Requirements): "(the unit normal when they coincide), and returns `shade(input, lights)` of a `Model` instance."
  with "(the unit normal when they coincide). On a back face (`SV_IsFrontFace` false) it then negates
  `worldNormal` and all four components of `worldTangent`, which reverses the shading normal exactly. With
  a `Model` instance it takes the surface s = `evaluate(input)` and a = `alphaOf(s)`, and:
  - `alphaTest` 1: discards the pixel when a < `alphaCutoff`.
  - `alphaTest` 2: takes the coverage k = `saturate((a − alphaCutoff) / max(fwidth(a), 1e-4) + 0.5)`, and
    discards the pixel when k is 0.
  - It returns `float4(shade(s, input, lights, o), w)`, where o is a with `alphaFades` and 1 without, and
    w is k with `alphaTest` 2 and o otherwise. The discards come before `shade`."
- **Add** (Forward shader, a new **Acceptance (build, a linked material):** part at the end): "- A linked
  test material's SPIR-V declares specialization constants of ids 0, 1 and 2, with the defaults 0, 0.5
  and false, and no other.
  - The test material of each built-in model, and of a game model whose `alphaOf` returns 1, is valid
  SPIR-V 1.3 for Vulkan 1.1."
- **Replace** (Material build › ngen_compile_material, Requirements): "`camera` at set 1 binding 0, and
  `mesh`'s push constants, `meshConstants`) must be one" with "`camera` at set 1 binding 0,
  `mesh`'s push constants, `meshConstants`, and the forward shader's specialization constants `alphaTest`,
  `alphaCutoff` and `alphaFades` at ids 0, 1 and 2) must be one"
- **Add** (Material build › ngen_compile_material, Acceptance): "- A material declaring a specialization
  constant of its own (`[[vk::constant_id(3)]] const bool extra = false;`, read in `evaluate`) fails the
  build, and the output names `extra` and says `is bound as specializationConstant`. It leaves no SPIR-V
  output."

**Migration:** the test shading models (`test_model`, `helped_model` and the `bad_no_*` models) take the
new members. A `bad_no_*` model still omits only the one member it is named for.

**Read first:** `ngen_renderer/shaders/material/` (all five modules), `cmake/material_reflection_check.cmake`,
`ngen_renderer/tests/mesh_push_constants.cmake` (a SPIR-V check to follow).

**Touchpoints:**

| Path / symbol | Create / modify | Kind |
|---|---|---|
| `ngen_renderer/shaders/material/shading.slang`, `unlit.slang`, `standard.slang`, `forward.slang` | modify | code |
| `cmake/material_reflection_check.cmake` (ngen's own parameters) | modify | code |
| `ngen_renderer/tests/shaders/models/*.slang` | modify | code |
| `ngen_renderer/tests/shaders/materials/` (a material with its own constant) | create | code |
| `ngen_renderer/tests/CMakeLists.txt`, `material_build/CMakeLists.txt`, `material_build.cmake`, a constants check script | modify | code |

**Fixed:** the interface members, the constants' names, ids, types and defaults, and that a material
module needs no edit: `IUnlitMaterial` and `IStandardMaterial` stay as they are.
**Free:** private helpers in the shaders, and the tests.
**Guardrails:**
- `fwidth(a)` is taken before any discard.
- The reflection check matches ngen's constants by name and id together, as it matches its bindings.
- slangc 2026.17 reflects a specialization constant as a global parameter of binding kind
  `specializationConstant`, with its id as `index`.

**Done when:**
- *Agent-checkable:* the build criteria above are covered by tests · CLAUDE.md's checks pass for the
  machine in use, and the Android APK builds, existing tests each checking what they checked. The colours
  a shader gives have no test here, because nothing runs a shader on the CPU; the milestone's example
  shows them.
- *Human check:* run `example_mesh`: the cube looks as it did.

**Delegation:** deep implementer, full review: it changes the interface every shading model implements.
