// Spec: material-build. Behaviour changes go through it.
// A material that must fail the build: a push-constant block of its own.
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

[[vk::push_constant]] ConstantBuffer<Extra> extraConstants;

struct Bad : IUnlitMaterial
{
    UnlitPins evaluate(MaterialInput input)
    {
        UnlitPins pins;
        pins.color = parameters.tint.rgb + extraConstants.extra.rgb;
        pins.alpha = 1.0;
        return pins;
    }
}

export struct Material : IUnlitMaterial = Bad;
