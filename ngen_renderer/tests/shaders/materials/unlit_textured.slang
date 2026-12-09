// Spec: material. Behaviour changes go through it.
// A test material for the Unlit model with a parameter block and two textures: it declares and uses binding 0 and
// bindings 1 to 4 of set 2. Its colour is the tint times both textures' samples.
import shading;
import unlit;

struct Parameters
{
    float4 tint;
}

[[vk::binding(0, 2)]] ConstantBuffer<Parameters> parameters;
[[vk::binding(1, 2)]] Texture2D<float4> baseTexture;
[[vk::binding(2, 2)]] SamplerState baseSampler;
[[vk::binding(3, 2)]] Texture2D<float4> maskTexture;
[[vk::binding(4, 2)]] SamplerState maskSampler;

struct UnlitTextured : IUnlitMaterial
{
    UnlitPins evaluate(MaterialInput input)
    {
        const float4 colour = parameters.tint * baseTexture.Sample(baseSampler, input.uv) *
                              maskTexture.Sample(maskSampler, input.uv);
        UnlitPins pins;
        pins.color = colour.rgb;
        pins.alpha = colour.a;
        return pins;
    }
}

export struct Material : IUnlitMaterial = UnlitTextured;
