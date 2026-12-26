// Spec: material-build. Behaviour changes go through it.
// A test material whose block holds a value and then a field of every resource ngen can bind.
import shading;
import unlit;

struct Parameters
{
    float4 tint;
    Texture1D<float4> line;
    Texture1DArray<float4> lines;
    Texture2D<float4> flat;
    Texture2DArray<float4> layers;
    Texture3D<float4> volume;
    TextureCube<float4> sky;
    TextureCubeArray<float4> skies;
    SamplerState smooth;
    StructuredBuffer<float4> items;
    ByteAddressBuffer bytes;
    Buffer<float4> texels;
    Texture2D<float4> set[4];
    SamplerState samplers[2];
}

[[vk::binding(0, 2)]] ParameterBlock<Parameters> parameters;

struct LayoutMaterial : IUnlitMaterial
{
    UnlitPins evaluate(MaterialInput input)
    {
        UnlitPins pins;
        pins.color = parameters.tint.rgb;
        pins.alpha = 1.0;
        return pins;
    }
}

export struct Material : IUnlitMaterial = LayoutMaterial;
