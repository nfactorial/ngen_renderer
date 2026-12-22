// Spec: material. Behaviour changes go through it.
// A test material for the shading model in ../models/bad_no_deferrable.slang, which omits `kDeferrable`.
import shading;
import bad_no_deferrable;

struct NoDeferrableModelMaterial : INoDeferrableModelMaterial
{
    NoDeferrableModelPins evaluate(MaterialInput input)
    {
        NoDeferrableModelPins pins;
        pins.color = float3(1.0);
        return pins;
    }
}

export struct Material : INoDeferrableModelMaterial = NoDeferrableModelMaterial;
