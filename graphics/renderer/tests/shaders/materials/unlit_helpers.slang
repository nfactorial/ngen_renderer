// Spec: material-build. Behaviour changes go through it.
// A test material for the Unlit model that imports a helper in a subfolder, which imports a second helper.
import shading;
import unlit;
import helpers.noise;

struct UnlitHelpers : IUnlitMaterial
{
    UnlitPins evaluate(MaterialInput input)
    {
        UnlitPins pins;
        pins.color = shaped(float3(input.uv0, 0.5));
        pins.alpha = 1.0;
        return pins;
    }
}

export struct Material : IUnlitMaterial = UnlitHelpers;
