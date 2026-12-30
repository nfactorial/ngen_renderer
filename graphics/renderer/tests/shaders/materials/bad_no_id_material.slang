// Spec: material. Behaviour changes go through it.
// A test material for the shading model in ../models/bad_no_id.slang, which omits `kId`.
import shading;
import bad_no_id;

struct NoIdModelMaterial : INoIdModelMaterial
{
    NoIdModelPins evaluate(MaterialInput input)
    {
        NoIdModelPins pins;
        pins.color = float3(1.0);
        return pins;
    }
}

export struct Material : INoIdModelMaterial = NoIdModelMaterial;
