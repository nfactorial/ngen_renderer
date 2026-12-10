// Spec: example. Behaviour changes go through it.
// The cube's material for the Standard model: a constant albedo, alpha, roughness and metalness from its parameter
// block, a flat normal and no emitted light.
import shading;
import standard;

struct Parameters
{
    float4 albedoAlpha;        // rgb albedo, a alpha
    float4 roughnessMetalness; // x roughness, y metalness, zw 0
}

[[vk::binding(0, 2)]] ConstantBuffer<Parameters> parameters;

struct MeshMaterial : IStandardMaterial
{
    StandardPins evaluate(MaterialInput input)
    {
        StandardPins pins;
        pins.albedo = parameters.albedoAlpha.rgb;
        pins.alpha = parameters.albedoAlpha.a;
        pins.normal = float3(0.0, 0.0, 1.0);
        pins.roughness = parameters.roughnessMetalness.x;
        pins.metalness = parameters.roughnessMetalness.y;
        pins.emissive = float3(0.0, 0.0, 0.0);
        return pins;
    }
}

export struct Material : IStandardMaterial = MeshMaterial;
