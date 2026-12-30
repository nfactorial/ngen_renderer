// Spec: material. Behaviour changes go through it.
// A test material for the Unlit model whose colour shows both UV sets: (uv0.x, uv1.x, uv1.y).
import shading;
import unlit;

struct UnlitUvSets : IUnlitMaterial
{
    UnlitPins evaluate(MaterialInput input)
    {
        UnlitPins pins;
        pins.color = float3(input.uv0.x, input.uv1);
        pins.alpha = 1.0;
        return pins;
    }
}

export struct Material : IUnlitMaterial = UnlitUvSets;
