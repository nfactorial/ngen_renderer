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

    NoSurfaceModelPins evaluate(MaterialInput input)
    {
        Material material;
        return material.evaluate(input);
    }

    float alphaOf(NoSurfaceModelPins pins)
    {
        return 1.0;
    }

    float3 shade(NoSurfaceModelPins pins, MaterialInput input, LightSetData lights, float opacity)
    {
        return pins.color * opacity;
    }
}

export struct Model : IShadingModel = NoSurfaceModel;
