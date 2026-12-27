// Spec: example-post-effects. Behaviour changes go through it.
// The post effects example's material for the Standard model: an albedo, roughness, metalness and glow from its
// ParameterBlock, with a flat normal. A glow's strength can take it far above what the display shows.
import shading;
import standard;

struct GlowParameters
{
    float4 albedo;             // rgb, a 1
    float4 roughnessMetalness; // x roughness, y metalness, zw 0
    float4 emissive;           // rgb the glow's colour, a its strength
}

[[vk::binding(0, 2)]] ParameterBlock<GlowParameters> parameters;

struct GlowMaterial : IStandardMaterial
{
    StandardPins evaluate(MaterialInput input)
    {
        StandardPins pins;
        pins.albedo = parameters.albedo.rgb;
        pins.alpha = parameters.albedo.a;
        pins.normal = float3(0.0, 0.0, 1.0);
        pins.roughness = parameters.roughnessMetalness.x;
        pins.metalness = parameters.roughnessMetalness.y;
        pins.emissive = parameters.emissive.rgb;
        pins.emissiveStrength = parameters.emissive.a;
        return pins;
    }
}

export struct Material : IStandardMaterial = GlowMaterial;
