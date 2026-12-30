// Spec: material. Behaviour changes go through it.
// A test material for the Unlit model whose colour and alpha a gpu test sets: the alpha may vary over the surface, the
// colour may show the normal the material is given, and it may be made to look the same at any exposure.
import shading;
import unlit;

struct Parameters
{
    float4 colorAlpha; // rgb colour, a alpha
    // xy: what uv0 adds to the alpha; z: the share of the world normal added to the colour; w: not 0 to divide the
    // colour by the exposure
    float4 variation;
}

[[vk::binding(0, 2)]] ParameterBlock<Parameters> parameters;

struct UnlitProbe : IUnlitMaterial
{
    UnlitPins evaluate(MaterialInput input)
    {
        UnlitPins pins;
        pins.color = parameters.colorAlpha.rgb + parameters.variation.z * input.worldNormal;
        pins.alpha = parameters.colorAlpha.a + dot(parameters.variation.xy, input.uv0);
        if (parameters.variation.w != 0.0)
        {
            pins.color /= exposure();
        }
        return pins;
    }
}

export struct Material : IUnlitMaterial = UnlitProbe;
