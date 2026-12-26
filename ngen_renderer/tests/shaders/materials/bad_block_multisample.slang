// Spec: material-build. Behaviour changes go through it.
// A test material whose block holds a multisampled texture.
import shading;
import unlit;

struct Parameters
{
    Texture2DMS<float4> samples;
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
