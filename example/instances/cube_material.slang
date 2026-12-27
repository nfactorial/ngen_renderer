// Spec: example-instances. Behaviour changes go through it.
// The instances example's material for the Standard model: an albedo from its ParameterBlock shaped over uv0 by its
// pattern texture, a roughness and metalness from the block, a flat normal and no emitted light.
import shading;
import standard;

struct CubeParameters
{
    float4 albedo;             // rgb, a unused
    float4 roughnessMetalness; // x roughness, y metalness, zw 0
    Texture2D<float4> pattern;
    SamplerState patternSampler;
}

[[vk::binding(0, 2)]] ParameterBlock<CubeParameters> parameters;

struct CubeMaterial : IStandardMaterial
{
    StandardPins evaluate(MaterialInput input)
    {
        StandardPins pins;
        pins.albedo = parameters.albedo.rgb * parameters.pattern.Sample(parameters.patternSampler, input.uv0).rgb;
        pins.alpha = 1.0;
        pins.normal = float3(0.0, 0.0, 1.0);
        pins.roughness = parameters.roughnessMetalness.x;
        pins.metalness = parameters.roughnessMetalness.y;
        pins.emissive = float3(0.0, 0.0, 0.0);
        return pins;
    }
}

export struct Material : IStandardMaterial = CubeMaterial;
