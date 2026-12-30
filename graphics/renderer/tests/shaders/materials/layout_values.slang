// Spec: material-build. Behaviour changes go through it.
// A test material whose block holds structs of values alone, which are value fields, among its resources.
import shading;
import unlit;

struct Style
{
    float4 colour;
    float weight;
}

struct Nothing
{
}

struct Parameters
{
    Style style;
    Style styles[2];
    Nothing nothing;
    Texture2D<float4> baseTexture;
}

[[vk::binding(0, 2)]] ParameterBlock<Parameters> parameters;

struct LayoutMaterial : IUnlitMaterial
{
    UnlitPins evaluate(MaterialInput input)
    {
        UnlitPins pins;
        pins.color = parameters.style.colour.rgb * parameters.styles[1].weight;
        pins.alpha = 1.0;
        return pins;
    }
}

export struct Material : IUnlitMaterial = LayoutMaterial;
