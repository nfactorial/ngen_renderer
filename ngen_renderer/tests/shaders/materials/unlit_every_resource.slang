// Spec: material-store. Behaviour changes go through it.
// A test material for the Unlit model whose block holds a value and a field of the kinds a material binds, an array of
// textures among them. Its colour is the sum of one value read from each, so a resource that is not bound shows in
// what is drawn; the order of an array's elements does not.
import shading;
import unlit;

struct Parameters
{
    float4 tint;
    Texture2D<float4> flats[2];
    Texture3D<float4> volume;
    TextureCube<float4> sky;
    SamplerState smooth;
    StructuredBuffer<float4> items;
    Buffer<float4> texels;
}

[[vk::binding(0, 2)]] ParameterBlock<Parameters> parameters;

struct UnlitEveryResource : IUnlitMaterial
{
    UnlitPins evaluate(MaterialInput input)
    {
        const float4 colour = parameters.tint + parameters.flats[0].Sample(parameters.smooth, input.uv0) +
                              parameters.flats[1].Sample(parameters.smooth, input.uv0) +
                              parameters.volume.Sample(parameters.smooth, float3(input.uv0, 0.5)) +
                              parameters.sky.Sample(parameters.smooth, float3(1.0, 0.0, 0.0)) + parameters.items[0] +
                              parameters.texels[0];
        UnlitPins pins;
        pins.color = colour.rgb;
        pins.alpha = 1.0;
        return pins;
    }
}

export struct Material : IUnlitMaterial = UnlitEveryResource;
