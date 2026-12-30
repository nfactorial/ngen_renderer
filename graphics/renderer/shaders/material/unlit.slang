// Spec: material. Behaviour changes go through it.
//
// The Unlit shading model: outputs its material's colour, a luminance in nits, scaled by its opacity and the view's
// exposure, ignoring its light set. A material whose colour is to look the same at any exposure divides it by
// `exposure()`. A material for it imports `unlit` and ends with
// `export struct Material : IUnlitMaterial = <its type>;`.
module unlit;

import shading;

public struct UnlitPins
{
    public float3 color;
    public float alpha;
}

public interface IUnlitMaterial
{
    public UnlitPins evaluate(MaterialInput input);
}

extern struct Material : IUnlitMaterial;

struct Unlit : IShadingModel
{
    typealias Surface = UnlitPins;
    static const uint kId = 0;
    static const bool kDeferrable = true;

    UnlitPins evaluate(MaterialInput input)
    {
        Material material;
        return material.evaluate(input);
    }

    float alphaOf(UnlitPins pins)
    {
        return pins.alpha;
    }

    float3 shade(UnlitPins pins, MaterialInput input, LightSetData lights, float opacity)
    {
        return pins.color * opacity * exposure();
    }
}

export struct Model : IShadingModel = Unlit;
