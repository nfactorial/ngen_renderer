// Spec: material-build. Behaviour changes go through it.
// A material that must fail the build: a specialization constant of its own with the name of ngen's alphaFades, at an id ngen has not taken.
import shading;
import unlit;

struct Parameters
{
    float4 tint;
}

[[vk::binding(0, 2)]] ParameterBlock<Parameters> parameters;

[[vk::constant_id(3)]] const bool alphaFades = false;

struct Bad : IUnlitMaterial
{
    UnlitPins evaluate(MaterialInput input)
    {
        UnlitPins pins;
        pins.color = alphaFades ? parameters.tint.rgb : float3(0.0, 0.0, 0.0);
        pins.alpha = 1.0;
        return pins;
    }
}

export struct Material : IUnlitMaterial = Bad;
