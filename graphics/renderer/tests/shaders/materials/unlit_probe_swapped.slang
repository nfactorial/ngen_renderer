// Spec: material-store. Behaviour changes go through it.
// A test material with unlit_probe's block and another colour, red and blue swapped, so a gpu test can replace one's
// shader with the other's.
import shading;
import unlit;

struct Parameters
{
    float4 colorAlpha; // rgb colour, a alpha
    float4 variation; // unused: here so the block is unlit_probe's
}

[[vk::binding(0, 2)]] ParameterBlock<Parameters> parameters;

struct UnlitProbeSwapped : IUnlitMaterial
{
    UnlitPins evaluate(MaterialInput input)
    {
        UnlitPins pins;
        pins.color = parameters.colorAlpha.bgr;
        pins.alpha = parameters.colorAlpha.a;
        return pins;
    }
}

export struct Material : IUnlitMaterial = UnlitProbeSwapped;
