// Spec: material-build. Behaviour changes go through it.
// A test material whose block is a buffer shaders write, with no struct.
import shading;
import unlit;

[[vk::binding(0, 2)]] ParameterBlock<RWStructuredBuffer<float4>> parameters;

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
