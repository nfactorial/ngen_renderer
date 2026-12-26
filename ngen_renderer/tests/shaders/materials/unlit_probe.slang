// Spec: material. Behaviour changes go through it.
// A test material for the Unlit model whose colour and alpha a gpu test sets: the alpha may vary over the surface, and
// the colour may show the normal the material is given.
import shading;
import unlit;

struct Parameters
{
    float4 colorAlpha; // rgb colour, a alpha
    float4 variation;  // xy: what uv0 adds to the alpha; z: the share of the world normal added to the colour; w 0
}

[[vk::binding(0, 2)]] ParameterBlock<Parameters> parameters;

struct UnlitProbe : IUnlitMaterial
{
    UnlitPins evaluate(MaterialInput input)
    {
        UnlitPins pins;
        pins.color = parameters.colorAlpha.rgb + parameters.variation.z * input.worldNormal;
        pins.alpha = parameters.colorAlpha.a + dot(parameters.variation.xy, input.uv0);
        return pins;
    }
}

export struct Material : IUnlitMaterial = UnlitProbe;
