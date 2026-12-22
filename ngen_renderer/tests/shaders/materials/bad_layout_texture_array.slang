// Spec: material-build. Behaviour changes go through it.
// A test material whose block holds a Texture2DArray, which the material store cannot bind as a texture.
import shading;
import unlit;

struct Parameters
{
    Texture2DArray<float4> layers;
    SamplerState layersSampler;
}

[[vk::binding(0, 2)]] ParameterBlock<Parameters> parameters;

struct LayoutMaterial : IUnlitMaterial
{
    UnlitPins evaluate(MaterialInput input)
    {
        UnlitPins pins;
        pins.color = parameters.layers.Sample(parameters.layersSampler, float3(input.uv, 0.0)).rgb;
        pins.alpha = 1.0;
        return pins;
    }
}

export struct Material : IUnlitMaterial = LayoutMaterial;
