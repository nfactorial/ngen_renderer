// Spec: material. Behaviour changes go through it.
// A test-only shading model that omits `Surface`, so a build that links it must fail.
module bad_no_surface;

import shading;

public struct NoSurfaceModelPins
{
    public float3 color;
}

public interface INoSurfaceModelMaterial
{
    public NoSurfaceModelPins evaluate(MaterialInput input);
}

extern struct Material : INoSurfaceModelMaterial;

struct NoSurfaceModel : IShadingModel
{
    static const uint kId = 4;
    static const bool kDeferrable = false;

    float4 shade(MaterialInput input, LightSetData lights)
    {
        Material material;
        return float4(material.evaluate(input).color, 1.0);
    }
}

export struct Model : IShadingModel = NoSurfaceModel;
