// Spec: material. Behaviour changes go through it.
// A test-only shading model that omits `kDeferrable`, so a build that links it must fail.
module bad_no_deferrable;

import shading;

public struct NoDeferrableModelPins
{
    public float3 color;
}

public interface INoDeferrableModelMaterial
{
    public NoDeferrableModelPins evaluate(MaterialInput input);
}

extern struct Material : INoDeferrableModelMaterial;

struct NoDeferrableModel : IShadingModel
{
    typealias Surface = NoDeferrableModelPins;
    static const uint kId = 4;

    NoDeferrableModelPins evaluate(MaterialInput input)
    {
        Material material;
        return material.evaluate(input);
    }

    float alphaOf(NoDeferrableModelPins pins)
    {
        return 1.0;
    }

    float3 shade(NoDeferrableModelPins pins, MaterialInput input, LightSetData lights, float opacity)
    {
        return pins.color * opacity;
    }
}

export struct Model : IShadingModel = NoDeferrableModel;
