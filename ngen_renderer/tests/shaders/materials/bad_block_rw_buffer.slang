// Spec: material-build. Behaviour changes go through it.
// A test material whose block holds a buffer shaders write, after a field ngen can bind and before another it cannot.
import shading;
import unlit;

struct Parameters
{
    StructuredBuffer<float4> readOnly;
    RWStructuredBuffer<float4> items;
    RWTexture2D<float4> later;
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
