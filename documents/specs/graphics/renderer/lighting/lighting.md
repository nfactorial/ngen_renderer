# Forward lighting — Spec

> - **Template:** v1 · **ID:** lighting
> - **Status:** ready
> - **Blocked by:** none
> - **Background (not needed to build):** Feature: [Renderer](../README.md) · Design: [renderer](../../../../design/renderer.md) · Technical: [renderer](../../../../technical/renderer.md) · Inputs: none

## Goal

The lights of a frame and how a shader sums them. A frame has an ambient colour and a pool of
up to 256 directional and point lights; a light set names up to 8 of the pool's lights. This
spec defines the C++ light types, the byte layout the pool and a set are uploaded in, and the
Slang module that sums a set's lights at a surface point through a per-light interface the
surface provides.

## Scope

**In:**
- `DirectionalLight`, `PointLight`, `Light` and `LightSet`, with their checks.
- `packLightPool` and `packLightSet`: the bytes of the pool's uniform block and of a set's push
  constant data.
- `lighting.slang`: the pool and set layouts in Slang, the light sample, the `ILitSurface`
  interface and the sum over a set.

**Out (non-goals):**
- Spot lights, area lights and shadows.
- Choosing which lights a mesh's set holds: the caller chooses them.
- Physical light units: a light's colour times its intensity is linear radiance, unitless.
- A BRDF: a surface's response to one light is the surface's own.
- Clustered or deferred lighting.

## Constraints and key decisions

- C++ types are in namespace `ngen::renderer`, in the `ngen_renderer` target. This spec creates
  no GPU resource and calls no device.
- `constexpr uint32_t kMaxLights = 256` and `constexpr uint32_t kMaxLightsPerSet = 8`.
- World space is the space of a mesh's world matrix and its camera's view. A directional light's
  `direction` is the direction its light travels.
- A point light's radiance at distance d is `color × intensity × falloff(d)`, where
  `falloff(d) = saturate(1 − (d / range)⁴)² / max(d², 0.0001)`: inverse square, windowed to 0 at
  `range`, because a light must reach exactly 0 to be left out of a set. A directional light's
  radiance is `color × intensity`, at every point.
- The pool block, `LightPoolData`, is 8224 bytes, laid out for a `ConstantBuffer` (std140):
  `float4 ambient` (rgb, a = 0) at offset 0; `uint4 count` (x = the light count, yzw = 0) at 16;
  then `LightData lights[256]` at 32, each 32 bytes: `float4 positionOrDirection` (a point
  light's position with w = 1, or a directional light's unit direction with w = 0) and
  `float4 radianceAndRange` (rgb = `color × intensity`, a = `range`, 0 for a directional light).
  Entries past the count are zero.
- The set data, `LightSetData`, is 48 bytes: `uint4 count` (x = the set's count, yzw = 0), then
  `uint4 indices[2]` holding the 8 indices in order, x to w; entries past the count are 0.
- In Slang the pool is `[[vk::binding(1, 0)]] ConstantBuffer<LightPoolData>`: the `Frame` group's
  binding 1, which a pipeline whose shader imports `lighting` declares as a `UniformBuffer`.

## Modules and interfaces

### Lights  (ngen_renderer/include/ngen/renderer/lighting.h)

The frame's light descriptions, their checks, and the bytes they are uploaded as.

**Interface:**
- `struct DirectionalLight { std::array<float, 3> direction{0, -1, 0}; std::array<float, 3> color{1, 1, 1}; float intensity = 1; }`
- `struct PointLight { std::array<float, 3> position{}; std::array<float, 3> color{1, 1, 1}; float intensity = 1; float range = 10; }`
- `using Light = std::variant<DirectionalLight, PointLight>`
- `struct LightSet { std::array<uint32_t, kMaxLightsPerSet> indices{}; uint32_t count = 0; }`:
  the first `count` indices name lights of the pool.
- `inline constexpr size_t kLightPoolBytes = 8224` and `inline constexpr size_t kLightSetBytes = 48`.
- `std::expected<std::vector<std::byte>, ngen::Error> packLightPool(const std::array<float, 3> &ambient, std::span<const Light> lights)`:
  `kLightPoolBytes` bytes in `LightPoolData`'s layout, lights in the order given.
- `std::expected<std::array<std::byte, kLightSetBytes>, ngen::Error> packLightSet(const LightSet &set, size_t poolSize)`:
  the bytes of `LightSetData`.

**Requirements:**
- `packLightPool` checks first: at most `kMaxLights` lights; every value is finite; `ambient`
  and each light's `color` and `intensity` are at or above 0; a directional light's `direction`
  has a length above 0, and is written normalised; a point light's `range` is above 0. A breach
  returns `InvalidArgument` whose message begins `packLightPool:` and names the light's index (or
  `ambient`, or the count).
- `packLightSet` checks `count` is at most `kMaxLightsPerSet` and each of the first `count`
  indices is below `poolSize`. A breach returns `InvalidArgument` whose message begins
  `packLightSet:` and names the count or the position of the index.

**Acceptance:**
- `packLightPool` of ambient (0.1, 0.2, 0.3), a directional light with direction (0, −2, 0),
  colour (1, 0.5, 0.25) and intensity 2, and a point light at (1, 2, 3) with colour (1, 1, 1),
  intensity 4 and range 10, gives 8224 bytes: floats (0.1, 0.2, 0.3, 0) at 0; uints (2, 0, 0, 0)
  at 16; floats (0, −1, 0, 0) and (2, 1, 0.5, 0) at 32; floats (1, 2, 3, 1) and (4, 4, 4, 10) at
  64; zero from 96 to the end.
- No lights gives a count of 0 and zero from 32 to the end. 256 lights pack; 257 return
  `InvalidArgument`.
- A directional light of direction (0, 0, 0), a point light of range 0, a negative intensity and
  a NaN colour component, each as light 1 of two, return `InvalidArgument` naming light 1.
- `packLightSet` of indices (5, 3) with count 2 and pool size 6 gives uints (2, 0, 0, 0),
  (5, 3, 0, 0), (0, 0, 0, 0). A count of 9 fails naming the count; index 6 at position 1 with pool
  size 6 fails naming position 1.

### Lighting shader module  (ngen_renderer/shaders/lighting/lighting.slang)

The Slang module that sums a light set at a surface point. A surface (a shading model's state at
one point) provides its response to one light; this module turns each of the set's lights into a
sample and adds up the responses.

**Interface:**
- `module lighting;`
- `public struct LightData`, `public struct LightPoolData` and `public struct LightSetData`, in
  the layouts above.
- `public struct LightSample { public float3 direction; public float3 radiance; }`: `direction`
  is unit length, from the surface point towards the light; `radiance` is the light's radiance
  arriving there.
- `public interface ILitSurface { public float3 respond(LightSample light); }`: the radiance the
  surface sends towards the viewer for that one light, its cosine term included.
- `public float3 ambientLight()`: the pool's ambient colour.
- `public float3 sumLights<S : ILitSurface>(S surface, float3 worldPosition, LightSetData set)`:
  the sum of `surface.respond` over the set's first `count` lights.

**Requirements:**
- `sumLights` loops `count` times, so a set of count 0 calls `respond` never. For a directional
  light the sample's `direction` is `−positionOrDirection.xyz` and its radiance is
  `radianceAndRange.rgb`. For a point light, with `v = position − worldPosition` and `d = |v|`,
  the direction is `v / d` (or (0, 0, 1) when d is 0) and the radiance is
  `radianceAndRange.rgb × falloff(d)` with `range = radianceAndRange.a`.
- The module declares the pool and no other resource.

**Acceptance (build):**
- A test module that implements `ILitSurface`, compiled with `lighting.slang` to modules and
  linked into a fragment shader calling `sumLights` and `ambientLight`, is valid SPIR-V 1.3 for
  Vulkan 1.1 and declares binding 1 of set 0.

## Build

**Read first:** `ngen_renderer/include/ngen/renderer/material.h` and
`ngen_renderer/source/material.cpp` (the error and validation style),
`ngen_renderer/tests/CMakeLists.txt` (how shader builds are tested with `spirv-val`), and the
[Materials](../material/material.md) spec as a map to the Slang module layout.

**Touchpoints:**

| Path / symbol | Create / modify | Kind |
|---|---|---|
| ngen_renderer/include/ngen/renderer/lighting.h | create | code |
| ngen_renderer/source/lighting.cpp | create | code |
| ngen_renderer/shaders/lighting/lighting.slang | create | code |
| ngen_renderer/CMakeLists.txt | modify | config |
| ngen_renderer/tests/lighting_tests.cpp, tests/CMakeLists.txt, tests/shaders/ (the build test's shaders) | create / modify | code |

**Fixed:** every name in *Interface*; the byte layouts and `[[vk::binding(1, 0)]]`; the falloff
formula; each new file opens with `// Spec: lighting. Behaviour changes go through it.`
**Free:** the tests, and how the build test compiles and links its modules.
**Guardrails:**
- `packLightPool` writes `kLightPoolBytes` bytes whatever the light count, since a uniform
  buffer's size is fixed when it is created.
- A pool and a set are checked whole before any byte is written; the result is an error or the
  full bytes, never partial.

**Done when:**
- *Agent-checkable:* every requirement and acceptance criterion above is covered by a test · the
  Windows build and tests pass, existing ones each checking what it checked.
- *Human check:* none of its own; the lit mesh in the example shows it at the milestone check.

**Delegation:** Sonnet implementer, full review. A new public interface and data layout that the
Standard model and the renderer build on.
