// Spec: material-build. Behaviour changes go through it.
// A test material whose block holds a struct with a texture in it, which ngen cannot bind.
import shading;
import unlit;

struct Inner
{
    Texture2D<float4> texture;
    SamplerState sampler;
}

struct Parameters
{
    Inner inner;
}

[[vk::binding(0, 2)]] ParameterBlock<Parameters> parameters;

struct LayoutMaterial : IUnlitMaterial
{
    UnlitPins evaluate(MaterialInput input)
    {
        UnlitPins pins;
        pins.color = parameters.inner.texture.Sample(parameters.inner.sampler, input.uv0).rgb;
        pins.alpha = 1.0;
        return pins;
    }
}

export struct Material : IUnlitMaterial = LayoutMaterial;
