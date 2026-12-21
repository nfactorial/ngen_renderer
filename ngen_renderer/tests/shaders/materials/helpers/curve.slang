// Spec: material-build. Behaviour changes go through it.
// A helper the test material's own helper imports, so the output depends on it only through two imports.
module curve;

public float3 curve(float3 value)
{
    return value * value;
}
