// Spec: material. Behaviour changes go through it.
// A test material for the Standard model whose every pin a gpu test sets.
import shading;
import standard;

struct Parameters
{
    float4 albedoAlpha;       // rgb albedo, a alpha
    float4 normalRoughness;   // xyz tangent-space normal, w roughness
    float4 emissiveMetalness; // rgb emissive, a metalness
    float4 specular;          // rgb specularColor, a specularWeight
    float4 iorStrength;       // x ior, y emissiveStrength, zw 0
}

[[vk::binding(0, 2)]] ParameterBlock<Parameters> parameters;

struct StandardProbe : IStandardMaterial
{
    StandardPins evaluate(MaterialInput input)
    {
        StandardPins pins;
        pins.albedo = parameters.albedoAlpha.rgb;
        pins.alpha = parameters.albedoAlpha.a;
        pins.normal = parameters.normalRoughness.xyz;
        pins.roughness = parameters.normalRoughness.w;
        pins.metalness = parameters.emissiveMetalness.a;
        pins.emissive = parameters.emissiveMetalness.rgb;
        pins.specularColor = parameters.specular.rgb;
        pins.specularWeight = parameters.specular.a;
        pins.ior = parameters.iorStrength.x;
        pins.emissiveStrength = parameters.iorStrength.y;
        return pins;
    }
}

export struct Material : IStandardMaterial = StandardProbe;
