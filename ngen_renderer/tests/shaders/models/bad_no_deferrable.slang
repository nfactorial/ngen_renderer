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

    float4 shade(MaterialInput input, LightSetData lights)
    {
        Material material;
        return float4(material.evaluate(input).color, 1.0);
    }
}

export struct Model : IShadingModel = NoDeferrableModel;
