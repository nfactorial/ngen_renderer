// Spec: material-build. Behaviour changes go through it.
// A material that must fail the build: a second ParameterBlock, at set 3.
import shading;
import unlit;

struct Parameters
{
    float4 tint;
}

[[vk::binding(0, 2)]] ParameterBlock<Parameters> parameters;

struct Extra
{
    float4 extra;
}

[[vk::binding(0, 3)]] ParameterBlock<Extra> second;

struct Bad : IUnlitMaterial
{
    UnlitPins evaluate(MaterialInput input)
    {
        UnlitPins pins;
        pins.color = parameters.tint.rgb + second.extra.rgb;
        pins.alpha = 1.0;
        return pins;
    }
}

export struct Material : IUnlitMaterial = Bad;
