// Spec: material-build. Behaviour changes go through it.
// A test material whose block holds a ConstantBuffer.
import shading;
import unlit;

struct Values
{
    float4 colour;
}

struct Parameters
{
    ConstantBuffer<Values> constants;
}

[[vk::binding(0, 2)]] ParameterBlock<Parameters> parameters;

struct LayoutMaterial : IUnlitMaterial
{
    UnlitPins evaluate(MaterialInput input)
    {
        UnlitPins pins;
        pins.color = float3(1.0);
        pins.alpha = 1.0;
        return pins;
    }
}

export struct Material : IUnlitMaterial = LayoutMaterial;
