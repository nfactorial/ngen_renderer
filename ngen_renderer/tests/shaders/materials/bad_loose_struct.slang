// Spec: material-build. Behaviour changes go through it.
// A material that must fail the build: a loose struct of a value and a texture outside its block.
import shading;
import unlit;

struct Parameters
{
    float4 tint;
}

[[vk::binding(0, 2)]] ParameterBlock<Parameters> parameters;

struct Loose
{
    float4 value;
    Texture2D<float4> texture;
}

Loose stray;

struct Bad : IUnlitMaterial
{
    UnlitPins evaluate(MaterialInput input)
    {
        UnlitPins pins;
        pins.color = parameters.tint.rgb + stray.value.rgb + stray.texture.Load(int3(0, 0, 0)).rgb;
        pins.alpha = 1.0;
        return pins;
    }
}

export struct Material : IUnlitMaterial = Bad;
