// Spec: material-build. Behaviour changes go through it.
// A test material for the Unlit model whose block holds two float4 values and no resources, for the layout header's field checks.
import shading;
import unlit;

struct Parameters
{
    float4 albedo;
    float4 roughness;
}

[[vk::binding(0, 2)]] ParameterBlock<Parameters> parameters;

struct LayoutMaterial : IUnlitMaterial
{
    UnlitPins evaluate(MaterialInput input)
    {
        UnlitPins pins;
        pins.color = parameters.albedo.rgb * parameters.roughness.rgb;
        pins.alpha = 1.0;
        return pins;
    }
}

export struct Material : IUnlitMaterial = LayoutMaterial;
