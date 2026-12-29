// Spec: example-upscaled. Behaviour changes go through it.
// The die's material for the Standard model: the die's albedo and roughness, and spots, marked by the red of its spots
// texture at uv1, of an albedo of their own.
import shading;
import standard;

struct DieParameters
{
    float4 albedoRoughness; // rgb the die's albedo, a its roughness
    float4 spotAlbedo;      // rgb the spots' albedo, a 0
    Texture2D<float4> spots;
    SamplerState spotsSampler;
}

[[vk::binding(0, 2)]] ParameterBlock<DieParameters> parameters;

struct DieMaterial : IStandardMaterial
{
    StandardPins evaluate(MaterialInput input)
    {
        const float spot = parameters.spots.Sample(parameters.spotsSampler, input.uv1).r;
        StandardPins pins;
        pins.albedo = lerp(parameters.albedoRoughness.rgb, parameters.spotAlbedo.rgb, spot);
        pins.roughness = parameters.albedoRoughness.a;
        return pins;
    }
}

export struct Material : IStandardMaterial = DieMaterial;
