// Spec: material-build. Behaviour changes go through it.
// A helper of the test material, kept in a subfolder of the material's folder; it imports a second helper.
module noise;

import helpers.curve;

public float3 shaped(float3 value)
{
    return curve(value);
}
