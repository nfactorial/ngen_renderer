// Spec: material. Behaviour changes go through it.
//
// The Unlit shading model: outputs its material's colour as it is, ignoring its light set. A material for it imports `unlit` and ends with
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

    float4 shade(MaterialInput input, LightSetData lights)
    {
        Material material;
        const UnlitPins pins = material.evaluate(input);
        return float4(pins.color, pins.alpha);
    }
}

export struct Model : IShadingModel = Unlit;
