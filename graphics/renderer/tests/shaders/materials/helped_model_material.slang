// Spec: material-build. Behaviour changes go through it.
// A test material for the test-only model in ../models that imports a helper of its own.
import shading;
import helped_model;

struct HelpedModelMaterial : IHelpedModelMaterial
{
    HelpedModelPins evaluate(MaterialInput input)
    {
        HelpedModelPins pins;
        pins.color = float3(input.uv0, 0.5);
        return pins;
    }
}

export struct Material : IHelpedModelMaterial = HelpedModelMaterial;
