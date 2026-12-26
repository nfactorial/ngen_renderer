// Spec: material-build. Behaviour changes go through it.
// A test material whose block is a texture, with no struct.
import shading;
import unlit;

[[vk::binding(0, 2)]] ParameterBlock<Texture2D<float4>> parameters;

struct LayoutMaterial : IUnlitMaterial
{
    UnlitPins evaluate(MaterialInput input)
    {
        UnlitPins pins;
        pins.color = parameters.Load(int3(0, 0, 0)).rgb;
        pins.alpha = 1.0;
        return pins;
    }
}

export struct Material : IUnlitMaterial = LayoutMaterial;
