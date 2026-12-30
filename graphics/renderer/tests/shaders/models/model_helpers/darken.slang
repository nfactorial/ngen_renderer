// Spec: material-build. Behaviour changes go through it.
// A helper of the test model with a helper, kept in a subfolder of the model's folder.
module darken;

public float darkenBy(float normalY)
{
    return 0.75 + 0.25 * normalY;
}
