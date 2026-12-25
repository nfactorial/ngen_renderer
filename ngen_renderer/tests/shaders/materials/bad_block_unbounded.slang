// Spec: material-build. Behaviour changes go through it.
// A test material whose block holds a texture array with no size.
import shading;
import unlit;

struct Parameters
{
    Texture2D<float4> textures[];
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
