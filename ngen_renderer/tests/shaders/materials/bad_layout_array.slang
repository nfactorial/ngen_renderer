// Spec: material-build. Behaviour changes go through it.
// A test material whose block holds an array of textures, which LAYOUT_HEADER cannot describe.
import shading;
import unlit;

struct Parameters
{
    Texture2D<float4> textures[2];
    SamplerState sampler0;
}

[[vk::binding(0, 2)]] ParameterBlock<Parameters> parameters;

struct LayoutMaterial : IUnlitMaterial
{
    UnlitPins evaluate(MaterialInput input)
    {
        UnlitPins pins;
        pins.color = parameters.textures[0].Load(int3(0, 0, 0)).rgb;
        pins.alpha = 1.0;
        return pins;
    }
}

export struct Material : IUnlitMaterial = LayoutMaterial;
