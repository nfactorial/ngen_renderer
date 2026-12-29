// Spec: lighting. Behaviour changes go through it.
//
// The lights of one view and how a shader sums them. The pool (the Frame group's binding 1) holds the view's ambient
// colour, its exposure and up to 256 lights; a LightSetData, pushed or bound by the caller, names up to 8 of them. A
// surface provides its response to one light through ILitSurface, and sumLights adds the responses up.
//
// Light is in photometric units: what `radiance` names here is lux, candela or nits as a shader receives it, already
// multiplied by the view's exposure.
module lighting;

// One light, 32 bytes. A point light's positionOrDirection is its position with w = 1; a directional light's is its
// unit direction (the way its light travels) with w = 0. radianceAndRange is colour times intensity times exposure,
// and the range of a point light (0 for a directional light).
public struct LightData
{
    public float4 positionOrDirection;
    public float4 radianceAndRange;
}

// 8224 bytes: ambient (rgb = ambient times exposure, a = the exposure), count (x), then the lights, zero past the
// count.
public struct LightPoolData
{
    public float4 ambient;
    public uint4 count;
    public LightData lights[256];
}

// 48 bytes: the set's count (x), then its 8 pool indices in order, x to w.
public struct LightSetData
{
    public uint4 count;
    public uint4 indices[2];
}

[[vk::binding(1, 0)]] ConstantBuffer<LightPoolData> lightPool;

// A light as seen from a surface point: the unit direction towards the light and the radiance arriving there,
// exposure included.
public struct LightSample
{
    public float3 direction;
    public float3 radiance;
}

public interface ILitSurface
{
    // The radiance the surface sends towards the viewer for that one light, its cosine term included.
    public float3 respond(LightSample light);
}

// The view's ambient colour, exposure included.
public float3 ambientLight()
{
    return lightPool.ambient.rgb;
}

// The view's exposure, for light a surface adds itself, or to divide by for a colour that is to look the same at any
// exposure.
public float exposure()
{
    return lightPool.ambient.a;
}

// Inverse square, windowed to 0 at range so that a light reaches exactly 0.
float falloff(float distance, float range)
{
    const float ratio = distance / range;
    const float window = saturate(1.0 - ratio * ratio * ratio * ratio);
    return window * window / max(distance * distance, 0.0001);
}

LightSample sampleLight(LightData light, float3 worldPosition)
{
    LightSample result;
    if (light.positionOrDirection.w == 0.0)
    {
        result.direction = -light.positionOrDirection.xyz;
        result.radiance = light.radianceAndRange.rgb;
    }
    else
    {
        const float3 toLight = light.positionOrDirection.xyz - worldPosition;
        const float distance = length(toLight);
        result.direction = distance == 0.0 ? float3(0.0, 0.0, 1.0) : toLight / distance;
        result.radiance = light.radianceAndRange.rgb * falloff(distance, light.radianceAndRange.a);
    }
    return result;
}

public float3 sumLights<S : ILitSurface>(S surface, float3 worldPosition, LightSetData set)
{
    float3 total = float3(0.0, 0.0, 0.0);
    for (uint i = 0; i < set.count.x; ++i)
    {
        const uint index = set.indices[i / 4][i % 4];
        total += surface.respond(sampleLight(lightPool.lights[index], worldPosition));
    }
    return total;
}
