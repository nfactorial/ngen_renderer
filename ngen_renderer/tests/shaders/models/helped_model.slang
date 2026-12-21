// Spec: material-build. Behaviour changes go through it.
// A test-only shading model that imports a helper kept in a subfolder beside it, as a game's model may.
module helped_model;

import shading;
import model_helpers.darken;

public struct HelpedModelPins
{
    public float3 color;
}

public interface IHelpedModelMaterial
{
    public HelpedModelPins evaluate(MaterialInput input);
}

extern struct Material : IHelpedModelMaterial;

struct HelpedModel : IShadingModel
{
    typealias Surface = HelpedModelPins;
    static const uint kId = 3;
    static const bool kDeferrable = false;

    float4 shade(MaterialInput input, LightSetData lights)
    {
        Material material;
        const HelpedModelPins pins = material.evaluate(input);
        return float4(pins.color * darkenBy(input.worldNormal.y), 1.0);
    }
}

export struct Model : IShadingModel = HelpedModel;
