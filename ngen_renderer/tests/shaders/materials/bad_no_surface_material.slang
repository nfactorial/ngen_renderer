// Spec: material. Behaviour changes go through it.
// A test material for the shading model in ../models/bad_no_surface.slang, which omits `Surface`.
import shading;
import bad_no_surface;

struct NoSurfaceModelMaterial : INoSurfaceModelMaterial
{
    NoSurfaceModelPins evaluate(MaterialInput input)
    {
        NoSurfaceModelPins pins;
        pins.color = float3(1.0);
        return pins;
    }
}

export struct Material : INoSurfaceModelMaterial = NoSurfaceModelMaterial;
