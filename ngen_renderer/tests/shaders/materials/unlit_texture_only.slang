// Spec: material-build. Behaviour changes go through it.
// A test material for the Unlit model whose block holds one texture and its sampler and no values, so they are at
// bindings 0 and 1 of set 2.
import shading;
import unlit;

struct Parameters
{
    Texture2D<float4> baseTexture;
    SamplerState baseSampler;
}

[[vk::binding(0, 2)]] ParameterBlock<Parameters> parameters;

struct UnlitTextureOnly : IUnlitMaterial
{
    UnlitPins evaluate(MaterialInput input)
    {
        const float4 colour = parameters.baseTexture.Sample(parameters.baseSampler, input.uv0);
        UnlitPins pins;
        pins.color = colour.rgb;
        pins.alpha = colour.a;
        return pins;
    }
}

export struct Material : IUnlitMaterial = UnlitTextureOnly;
