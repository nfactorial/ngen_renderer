// Spec: material. Behaviour changes go through it.
// A test-only shading model that omits `kId`, so a build that links it must fail.
module bad_no_id;

import shading;

public struct NoIdModelPins
{
    public float3 color;
}

public interface INoIdModelMaterial
{
    public NoIdModelPins evaluate(MaterialInput input);
}

extern struct Material : INoIdModelMaterial;

struct NoIdModel : IShadingModel
{
    typealias Surface = NoIdModelPins;
    static const bool kDeferrable = false;

    NoIdModelPins evaluate(MaterialInput input)
    {
        Material material;
        return material.evaluate(input);
    }

    float alphaOf(NoIdModelPins pins)
    {
        return 1.0;
    }

    float3 shade(NoIdModelPins pins, MaterialInput input, LightSetData lights, float opacity)
    {
        return pins.color * opacity;
    }
}

export struct Model : IShadingModel = NoIdModel;
