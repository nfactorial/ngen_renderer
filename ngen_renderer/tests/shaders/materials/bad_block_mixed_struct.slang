// Spec: material-build. Behaviour changes go through it.
// A test material whose block holds an array of structs, each of a value and a texture.
import shading;
import unlit;

struct Inner
{
    float4 colour;
    Texture2D<float4> texture;
}

struct Parameters
{
    Inner inners[2];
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
