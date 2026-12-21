// Spec: material-build. Behaviour changes go through it.
// A material that must fail the build: a loose value global outside its block.
import shading;
import unlit;

struct Parameters
{
    float4 tint;
}

[[vk::binding(0, 2)]] ParameterBlock<Parameters> parameters;

uniform float4 stray;

struct Bad : IUnlitMaterial
{
    UnlitPins evaluate(MaterialInput input)
    {
        UnlitPins pins;
        pins.color = parameters.tint.rgb + stray.rgb;
        pins.alpha = 1.0;
        return pins;
    }
}

export struct Material : IUnlitMaterial = Bad;
