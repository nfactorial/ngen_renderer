// Spec: example-mesh. Behaviour changes go through it.
// The die's material for the Standard model: an albedo, alpha, roughness, metalness, index of refraction and specular
// weight and colour from its ParameterBlock, a flat normal, and glowing spots: the block's emissive colour times its
// spots texture at uv1, at the block's emissive strength.
import shading;
import standard;

struct Parameters
{
    float4 albedoAlpha;   // rgb albedo, a alpha
    float4 surface;       // x roughness, y metalness, z index of refraction, w specular weight
    float4 specularColor; // rgb, a 0
    float4 emissive;      // rgb the spots' colour, a the emissive strength
    Texture2D<float4> spots;
    SamplerState spotsSampler;
}

[[vk::binding(0, 2)]] ParameterBlock<Parameters> parameters;

struct MeshMaterial : IStandardMaterial
{
    StandardPins evaluate(MaterialInput input)
    {
        StandardPins pins;
        pins.albedo = parameters.albedoAlpha.rgb;
        pins.alpha = parameters.albedoAlpha.a;
        pins.normal = float3(0.0, 0.0, 1.0);
        pins.roughness = parameters.surface.x;
        pins.metalness = parameters.surface.y;
        pins.ior = parameters.surface.z;
        pins.specularWeight = parameters.surface.w;
        pins.specularColor = parameters.specularColor.rgb;
        pins.emissive = parameters.emissive.rgb * parameters.spots.Sample(parameters.spotsSampler, input.uv1).rgb;
        pins.emissiveStrength = parameters.emissive.a;
        return pins;
    }
}

export struct Material : IStandardMaterial = MeshMaterial;
