// Spec: material-build. Behaviour changes go through it.
// A material that must fail the build: an undecorated texture, which Slang places in set 0.
import shading;
import unlit;

struct Parameters
{
    float4 tint;
}

[[vk::binding(0, 2)]] ParameterBlock<Parameters> parameters;

Texture2D<float4> stray;

struct Bad : IUnlitMaterial
{
    UnlitPins evaluate(MaterialInput input)
    {
        UnlitPins pins;
        pins.color = parameters.tint.rgb + stray.Load(int3(0, 0, 0)).rgb;
        pins.alpha = 1.0;
        return pins;
    }
}

export struct Material : IUnlitMaterial = Bad;
