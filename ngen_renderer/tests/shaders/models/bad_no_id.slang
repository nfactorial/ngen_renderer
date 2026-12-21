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

    float4 shade(MaterialInput input, LightSetData lights)
    {
        Material material;
        return float4(material.evaluate(input).color, 1.0);
    }
}

export struct Model : IShadingModel = NoIdModel;
