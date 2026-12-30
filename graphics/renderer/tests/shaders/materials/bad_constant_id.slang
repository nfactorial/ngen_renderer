// Spec: material-build. Behaviour changes go through it.
// A material that must fail the build: a specialization constant of its own at the id of ngen's alphaFades.
import shading;
import unlit;

struct Parameters
{
    float4 tint;
}

[[vk::binding(0, 2)]] ParameterBlock<Parameters> parameters;

[[vk::constant_id(2)]] const bool extra = false;

struct Bad : IUnlitMaterial
{
    UnlitPins evaluate(MaterialInput input)
    {
        UnlitPins pins;
        pins.color = extra ? parameters.tint.rgb : float3(0.0, 0.0, 0.0);
        pins.alpha = 1.0;
        return pins;
    }
}

export struct Material : IUnlitMaterial = Bad;
