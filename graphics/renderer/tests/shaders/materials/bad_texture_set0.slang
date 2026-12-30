// Spec: material-build. Behaviour changes go through it.
// A material that must fail the build: a texture at binding 1 of set 0, beside its block.
import shading;
import unlit;

struct Parameters
{
    float4 tint;
}

[[vk::binding(0, 2)]] ParameterBlock<Parameters> parameters;

[[vk::binding(1, 0)]] Texture2D<float4> stray;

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
