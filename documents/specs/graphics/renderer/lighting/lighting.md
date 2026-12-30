# Forward lighting — Spec

> - **Template:** v1 · **ID:** lighting
> - **Status:** built
> - **Blocked by:** none
> - **Background (not needed to build):** Feature: [Renderer](../README.md) · Design: [renderer](../../../../design/renderer.md) · Technical: [renderer](../../../../technical/renderer.md) · Inputs: none

## Goal

The lights of one view and how a shader sums them. A view, one of the pictures a frame draws, has
an ambient colour, an exposure and a pool of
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
- A BRDF: a surface's response to one light is the surface's own.
- Clustered or deferred lighting.
- Automatic exposure, and exposure from an aperture, a shutter time and an ISO value. Tone mapping.

## Constraints and key decisions

- C++ types are in namespace `ngen::renderer`, in the `ngen_renderer` target. This spec creates
  no GPU resource and calls no device.
- `constexpr uint32_t kMaxLights = 256` and `constexpr uint32_t kMaxLightsPerSet = 8`.
- World space is the space of a mesh's world matrix and its camera's view. A directional light's
  `direction` is the direction its light travels.
- Light is in photometric units, a world unit being one metre: a directional light's
  `color × intensity` is the illuminance in lux of a surface facing it, a point light's is its luminous
  intensity in candela, and the ambient colour is the luminance in nits (cd/m²) of light arriving evenly
  from every direction. `radiance` in this spec names these values as a shader receives them.
- A view's exposure is a factor above 0 that every light value is multiplied by before it is shaded,
  because real values pass the largest 16-bit float, 65504. For a camera setting EV100 it is
  1 / (1.2 × 2^EV100), which takes the brightest luminance that setting holds to 1.
- A point light's radiance at distance d is `color × intensity × exposure × falloff(d)`, where
  `falloff(d) = saturate(1 − (d / range)⁴)² / max(d², 0.0001)`: inverse square, windowed to 0 at
  `range`, because a light must reach exactly 0 to be left out of a set. A directional light's
  radiance is `color × intensity × exposure`, at every point.
- The pool block, `LightPoolData`, is 8224 bytes, laid out for a `ConstantBuffer` (std140):
  `float4 ambient` (rgb = ambient × exposure, a = the exposure) at offset 0;
  `uint4 count` (x = the light count, yzw = 0) at 16; then `LightData lights[256]` at 32, each 32 bytes: `float4 positionOrDirection` (a point
  light's position with w = 1, or a directional light's unit direction with w = 0) and
  `float4 radianceAndRange` (rgb = `color × intensity × exposure`, a = `range`, 0 for a directional light).
  Entries past the count are zero.
- The set data, `LightSetData`, is 48 bytes: `uint4 count` (x = the set's count, yzw = 0), then
  `uint4 indices[2]` holding the 8 indices in order, x to w; entries past the count are 0.
- In Slang the pool is `[[vk::binding(1, 0)]] ConstantBuffer<LightPoolData>`: the `Frame` group's
  binding 1, which a pipeline whose shader imports `lighting` declares as a `UniformBuffer`.
- The C++ tests are in `ngen_renderer_tests`, and use the target's shared check of what an error's
  message mentions.

## Modules and interfaces

### Lights  (graphics/renderer/include/ngen/renderer/lighting.h)

A view's light descriptions, their checks, and the bytes they are uploaded as.

**Interface:**
- `struct DirectionalLight { std::array<float, 3> direction{0, -1, 0}; std::array<float, 3> color{1, 1, 1}; float intensity = 1; }`
- `struct PointLight { std::array<float, 3> position{}; std::array<float, 3> color{1, 1, 1}; float intensity = 1; float range = 10; }`
- `using Light = std::variant<DirectionalLight, PointLight>`
- `struct LightSet { std::array<uint32_t, kMaxLightsPerSet> indices{}; uint32_t count = 0; }`:
  the first `count` indices name lights of the pool.
- `float exposureOf(float ev100)`: 1 / (1.2 × 2^ev100).
- `float candelaOf(float lumens)`: the luminous intensity of a point light that sends out that much light in
  all, lumens / 4π.
- `inline constexpr size_t kLightPoolBytes = 8224` and `inline constexpr size_t kLightSetBytes = 48`.
- `std::expected<void, ngen::Error> packLightPool(const std::array<float, 3> &ambient, float exposure, std::span<const Light> lights, std::span<std::byte, kLightPoolBytes> pool)`:
  writes all of `pool` in `LightPoolData`'s layout, lights in the order given; on an error `pool` is left as it was.
- `std::expected<std::array<std::byte, kLightSetBytes>, ngen::Error> packLightSet(const LightSet &set, size_t poolSize)`:
  the bytes of `LightSetData`.

**Requirements:**
- `packLightPool` checks first: at most `kMaxLights` lights; `exposure` is finite and above 0;
  every value is finite; `ambient` and each light's `color` and `intensity` are at or above 0, and every component of
  `ambient × exposure` and of each light's `color × intensity × exposure`, multiplied in that order, is
  finite; a directional light's `direction`
  has a finite length above 0 (computed directly, so one that overflows or underflows fails), and
  is written normalised; a point light's `range` is above 0. A breach
  returns `InvalidArgument` whose message begins `packLightPool:` and names the light's index (or
  `ambient`, `exposure` or the count).
- `packLightSet` checks `count` is at most `kMaxLightsPerSet` and each of the first `count`
  indices is below `poolSize`. A breach returns `InvalidArgument` whose message begins
  `packLightSet:` and names the count or the position of the index.

**Acceptance:**
- `packLightPool` of ambient (0.1, 0.2, 0.3), exposure 1, a directional light with direction (0, −2, 0),
  colour (1, 0.5, 0.25) and intensity 2, and a point light at (1, 2, 3) with colour (1, 1, 1),
  intensity 4 and range 10, writes 8224 bytes: floats (0.1, 0.2, 0.3, 1) at 0; uints (2, 0, 0, 0)
  at 16; floats (0, −1, 0, 0) and (2, 1, 0.5, 0) at 32; floats (1, 2, 3, 1) and (4, 4, 4, 10) at
  64; zero from 96 to the end.
- No lights gives a count of 0 and zero from 32 to the end. 256 lights pack; 257 return
  `InvalidArgument`.
- A directional light of direction (0, 0, 0), a point light of range 0, a negative intensity, a
  NaN colour component and colour (3e38, 1, 1) with intensity 2, each as light 1 of two, return `InvalidArgument` naming light 1.
- `packLightSet` of indices (5, 3) with count 2 and pool size 6 gives uints (2, 0, 0, 0),
  (5, 3, 0, 0), (0, 0, 0, 0). A count of 9 fails naming the count; index 6 at position 1 with pool
  size 6 fails naming position 1.
- Packing no lights into a pool that held 256 gives the same bytes as packing them into a zeroed one. A failed packing
  leaves the pool's bytes as they were.
- The same with exposure 0.5 writes (0.05, 0.1, 0.15, 0.5) at 0, (0, −1, 0, 0) and (1, 0.5, 0.25, 0) at 32,
  and (1, 2, 3, 1) and (2, 2, 2, 10) at 64.
- An exposure of 0, −1, NaN or infinity returns `InvalidArgument` naming `exposure`. Colour (1e30, 1, 1) with
  intensity 1 and exposure 1e10, as light 1 of two, returns it naming light 1.
- `exposureOf` gives 0.8333 for 0 and 2.543e-5 for 15. `candelaOf(800)` is 63.66.

### Lighting shader module  (graphics/renderer/shaders/lighting/lighting.slang)

The Slang module that sums a light set at a surface point. A surface (a shading model's state at
one point) provides its response to one light; this module turns each of the set's lights into a
sample and adds up the responses.

**Interface:**
- `module lighting;`
- `public struct LightData`, `public struct LightPoolData` and `public struct LightSetData`, in
  the layouts above.
- `public struct LightSample { public float3 direction; public float3 radiance; }`: `direction`
  is unit length, from the surface point towards the light; `radiance` is the light's radiance,
  exposure included, arriving there.
- `public interface ILitSurface { public float3 respond(LightSample light); }`: the radiance the
  surface sends towards the viewer for that one light, its cosine term included.
- `public float3 ambientLight()`: the pool's ambient colour, exposure included.
- `public float exposure()`: the view's exposure, for light a surface adds itself, or to divide by for a
  colour that is to look the same at any exposure.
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
