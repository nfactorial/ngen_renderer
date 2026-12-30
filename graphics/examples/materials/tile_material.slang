// Spec: example-materials. Behaviour changes go through it.
// The materials example's one material, for the Standard model: a constant albedo, alpha, roughness and metalness from
// its ParameterBlock, shaped over uv0 by rings in the alpha and a checkerboard in the albedo, with a flat normal and no
// emitted light.
import shading;
import standard;

struct TileParameters
{
    float4 albedoAlpha;        // rgb albedo, a alpha
    float4 roughnessMetalness; // x roughness, y metalness, zw 0
    float4 pattern;            // x alpha rings and y checkerboard squares per side, each 0 for none; zw 0
}

[[vk::binding(0, 2)]] ParameterBlock<TileParameters> parameters;

static const float kTwoPi = 6.28318530717959;

struct TileMaterial : IStandardMaterial
{
    StandardPins evaluate(MaterialInput input)
    {
        StandardPins pins;
        pins.albedo = parameters.albedoAlpha.rgb;
        pins.alpha = parameters.albedoAlpha.a;
        const float rings = parameters.pattern.x;
        if (rings > 0.0)
        {
            const float r = length(input.uv0 - float2(0.5, 0.5));
            pins.alpha *= 0.5 + 0.5 * cos(kTwoPi * rings * r);
        }
        const float squares = parameters.pattern.y;
        if (squares > 0.0)
        {
            const float2 square = floor(input.uv0 * squares);
            if (fmod(square.x + square.y, 2.0) != 0.0)
            {
                pins.albedo *= 0.25;
            }
        }
        pins.normal = float3(0.0, 0.0, 1.0);
        pins.roughness = parameters.roughnessMetalness.x;
        pins.metalness = parameters.roughnessMetalness.y;
        pins.emissive = float3(0.0, 0.0, 0.0);
        return pins;
    }
}

export struct Material : IStandardMaterial = TileMaterial;
