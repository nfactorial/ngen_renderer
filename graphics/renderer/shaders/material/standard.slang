// Spec: material. Behaviour changes go through it.
//
// The Standard (metallic-roughness) shading model: a physically based BRDF over the mesh's lights, plus ambient and
// emitted light. A material for it imports `standard` and ends with `export struct Material : IStandardMaterial = <its type>;`.
module standard;

import shading;

// normal is in tangent space, (0, 0, 1) for a flat surface; roughness, metalness and specularWeight are from 0 to 1,
// ior is at least 1, and specularColor and emissiveStrength are at least 0. ior and the specular pins shape a non-metal's
// reflection only. emissive times emissiveStrength is a luminance in nits.
public struct StandardPins
{
    public float3 albedo;
    public float alpha;
    public float3 normal;
    public float roughness;
    public float metalness;
    public float3 emissive;
    public float ior;
    public float specularWeight;
    public float3 specularColor;
    public float emissiveStrength;

    // The pins' defaults, so that a material sets only those it changes. It is written out because Slang runs only a
    // written __init for a bare `StandardPins pins;`: with member initialisers alone the pins would be undefined.
    public __init()
    {
        albedo = float3(1.0, 1.0, 1.0);
        alpha = 1.0;
        normal = float3(0.0, 0.0, 1.0);
        roughness = 1.0;
        metalness = 0.0;
        emissive = float3(0.0, 0.0, 0.0);
        ior = 1.5;
        specularWeight = 1.0;
        specularColor = float3(1.0, 1.0, 1.0);
        emissiveStrength = 1.0;
    }
}

public interface IStandardMaterial
{
    public StandardPins evaluate(MaterialInput input);
}

extern struct Material : IStandardMaterial;

static const float kPi = 3.14159265358979;
// The largest 16-bit float. The BRDF's results are held to it so that they would stay finite at 16 bits.
static const float kHalfMax = 65504.0;

// One surface point's response to a light: GGX distribution, height-correlated Smith visibility, Schlick Fresnel and
// Lambert diffuse. A light's radiance is used as it is, its exposure being in it. The arithmetic is arranged to stay
// finite and accurate in 16-bit floats, though the types are 32-bit.
struct StandardSurface : ILitSurface
{
    float3 normal;
    float3 viewDirection;
    float3 diffuseColor;
    float3 f0;
    float f90;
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
        // 1 - NoH^2 comes from the cross product, because subtracting loses it at 16 bits. With h below the surface NoH
        // is 0, so it is 1, where the cross product would fall towards 0 and make the highlight far too bright. A NaN h
        // (l exactly -v) takes the 1 too.
        const float3 nxh = cross(n, h);
        const float oneMinusNoH2 = dot(n, h) > 0.0 ? dot(nxh, nxh) : 1.0;
        const float noHAlpha = noH * alpha;
        const float k = alpha / (oneMinusNoH2 + noHAlpha * noHAlpha);
        const float d = k * k / kPi;
        const float vis = 0.5 / (noL * sqrt(noV * noV * (1.0 - a2) + a2) + noV * sqrt(noL * noL * (1.0 - a2) + a2));
        const float3 f = f0 + (f90 - f0) * pow(1.0 - loH, 5.0);

        // Limited before F scales it, so that an infinite value times an F of 0 cannot arise.
        const float specular = min(d * vis, kHalfMax);

        return min((diffuseColor / kPi + specular * f) * light.radiance * noL, float3(kHalfMax));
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
        const float roughness = clamp(pins.roughness, 0.089, 1.0);
        surface.alpha = roughness * roughness;
        const float iorRatio = (pins.ior - 1.0) / (pins.ior + 1.0);
        const float3 nonMetalReflectance =
            min(iorRatio * iorRatio * pins.specularColor, float3(1.0, 1.0, 1.0)) * pins.specularWeight;
        surface.f0 = lerp(nonMetalReflectance, pins.albedo, pins.metalness);
        surface.f90 = lerp(pins.specularWeight, 1.0, pins.metalness);
        surface.diffuseColor = pins.albedo * (1.0 - pins.metalness) * opacity;

        const float3 color = ambientLight() * pins.albedo * opacity + sumLights(surface, input.worldPosition, lights)
                             + pins.emissive * pins.emissiveStrength * exposure();
        return min(color, float3(kHalfMax));
    }
}

export struct Model : IShadingModel = Standard;
