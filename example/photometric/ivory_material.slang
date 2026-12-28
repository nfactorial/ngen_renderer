// Spec: example-photometric. Behaviour changes go through it.
// The die's material for the Standard model: the die's albedo and roughness, and spots, marked by the red of its spots
// texture at uv1, of an albedo of their own that glow: the glow's colour at its luminance in nits.
import shading;
import standard;

struct IvoryParameters
{
    float4 albedoRoughness; // rgb the die's albedo, a its roughness
    float4 spotAlbedo;      // rgb the spots' albedo, a 0
    float4 glow;            // rgb the glow's colour, a its luminance in nits
    Texture2D<float4> spots;
    SamplerState spotsSampler;
}

[[vk::binding(0, 2)]] ParameterBlock<IvoryParameters> parameters;

struct IvoryMaterial : IStandardMaterial
{
    StandardPins evaluate(MaterialInput input)
    {
        const float spot = parameters.spots.Sample(parameters.spotsSampler, input.uv1).r;
        StandardPins pins;
        pins.albedo = lerp(parameters.albedoRoughness.rgb, parameters.spotAlbedo.rgb, spot);
        pins.roughness = parameters.albedoRoughness.a;
        // In nits, so it is passed on as it is: Standard applies the exposure.
        pins.emissive = parameters.glow.rgb * spot;
        pins.emissiveStrength = parameters.glow.a;
        return pins;
    }
}

export struct Material : IStandardMaterial = IvoryMaterial;
