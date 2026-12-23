// Spec: material. Behaviour changes go through it.
//
// The Standard (metallic-roughness) shading model: a physically based BRDF over the mesh's lights, plus ambient and
// emitted light. A material for it imports `standard` and ends with `export struct Material : IStandardMaterial = <its type>;`.
module standard;

import shading;

// normal is in tangent space, (0, 0, 1) for a flat surface; roughness and metalness are from 0 to 1.
public struct StandardPins
{
    public float3 albedo;
    public float alpha;
    public float3 normal;
    public float roughness;
    public float metalness;
    public float3 emissive;
}

public interface IStandardMaterial
{
    public StandardPins evaluate(MaterialInput input);
}

extern struct Material : IStandardMaterial;

static const float kPi = 3.14159265358979;

// One surface point's response to a light: GGX distribution, height-correlated Smith visibility, Schlick Fresnel and
// Lambert diffuse. Light radiance is radiometric and used as it is.
struct StandardSurface : ILitSurface
{
    float3 normal;
    float3 viewDirection;
    float3 diffuseColor;
    float3 f0;
    float alpha;

    float3 respond(LightSample light)
    {
        const float3 l = light.direction;
        const float3 n = normal;
        const float3 v = viewDirection;
        const float noL = dot(n, l);
        if (noL <= 0.0)
        {
            return float3(0.0, 0.0, 0.0);
        }
        const float3 h = normalize(l + v);
        const float noV = max(dot(n, v), 1e-4);
        const float noH = saturate(dot(n, h));
        const float loH = saturate(dot(l, h));

        const float a2 = alpha * alpha;
        const float denominator = noH * noH * (a2 - 1.0) + 1.0;
        const float d = a2 / (kPi * denominator * denominator);
        const float vis = 0.5 / (noL * sqrt(noV * noV * (1.0 - a2) + a2) + noV * sqrt(noL * noL * (1.0 - a2) + a2));
        const float3 f = f0 + (1.0 - f0) * pow(1.0 - loH, 5.0);

        return (diffuseColor / kPi + d * vis * f) * light.radiance * noL;
    }
}

struct Standard : IShadingModel
{
    typealias Surface = StandardPins;
    static const uint kId = 1;
    static const bool kDeferrable = true;

    StandardPins evaluate(MaterialInput input)
    {
        Material material;
        return material.evaluate(input);
    }

    float alphaOf(StandardPins pins)
    {
        return pins.alpha;
    }

    // Opacity scales the diffuse and ambient light only, so a transparent surface keeps its highlights.
    float3 shade(StandardPins pins, MaterialInput input, LightSetData lights, float opacity)
    {
        const float3 bitangent = cross(input.worldNormal, input.worldTangent.xyz) * input.worldTangent.w;
        StandardSurface surface;
        surface.normal = normalize(input.worldTangent.xyz * pins.normal.x + bitangent * pins.normal.y
                                   + input.worldNormal * pins.normal.z);
        surface.viewDirection = input.viewDirection;
        const float roughness = clamp(pins.roughness, 0.045, 1.0);
        surface.alpha = roughness * roughness;
        surface.f0 = lerp(float3(0.04, 0.04, 0.04), pins.albedo, pins.metalness);
        surface.diffuseColor = pins.albedo * (1.0 - pins.metalness) * opacity;

        return ambientLight() * pins.albedo * opacity + sumLights(surface, input.worldPosition, lights) + pins.emissive;
    }
}

export struct Model : IShadingModel = Standard;
