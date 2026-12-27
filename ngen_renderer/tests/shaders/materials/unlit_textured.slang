// Spec: material-build. Behaviour changes go through it.
// A test material for the Unlit model with a parameter block and two textures: its block holds the tint at binding 0
// and the textures and samplers at bindings 1 to 4 of set 2. Its colour is the tint times both textures' samples.
import shading;
import unlit;

struct Parameters
{
    float4 tint;
    Texture2D<float4> baseTexture;
    SamplerState baseSampler;
    Texture2D<float4> maskTexture;
    SamplerState maskSampler;
}

[[vk::binding(0, 2)]] ParameterBlock<Parameters> parameters;

struct UnlitTextured : IUnlitMaterial
{
    UnlitPins evaluate(MaterialInput input)
    {
        const float4 colour = parameters.tint * parameters.baseTexture.Sample(parameters.baseSampler, input.uv0) *
                              parameters.maskTexture.Sample(parameters.maskSampler, input.uv0);
        UnlitPins pins;
        pins.color = colour.rgb;
        pins.alpha = colour.a;
        return pins;
    }
}

export struct Material : IUnlitMaterial = UnlitTextured;
