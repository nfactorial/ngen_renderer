// Spec: material-build. Behaviour changes go through it.
// A test material whose block holds a StructuredBuffer, which LAYOUT_HEADER cannot describe.
import shading;
import unlit;

struct Parameters
{
    StructuredBuffer<float4> items;
}

[[vk::binding(0, 2)]] ParameterBlock<Parameters> parameters;

struct LayoutMaterial : IUnlitMaterial
{
    UnlitPins evaluate(MaterialInput input)
    {
        UnlitPins pins;
        pins.color = parameters.items[0].rgb;
        pins.alpha = 1.0;
        return pins;
    }
}

export struct Material : IUnlitMaterial = LayoutMaterial;
