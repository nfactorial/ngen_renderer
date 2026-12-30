// Spec: material-build. Behaviour changes go through it.
// A material for the Unlit model that exports no Material, which must fail the build.
import shading;
import unlit;

struct NoExport : IUnlitMaterial
{
    UnlitPins evaluate(MaterialInput input)
    {
        UnlitPins pins;
        pins.color = float3(1.0, 0.0, 0.0);
        pins.alpha = 1.0;
        return pins;
    }
}
