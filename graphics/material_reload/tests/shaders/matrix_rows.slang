// Spec: material-reload. Behaviour changes go through it.
// A test material whose block holds a matrix with no layout of its own and then a vector, whose offset is 64 when matrices
// are column-major, as slangc has them, and 48 when they are row-major.
import shading;
import unlit;

struct Parameters
{
    float3x4 rows;
    float4 after;
}

[[vk::binding(0, 2)]] ParameterBlock<Parameters> parameters;

struct MatrixRows : IUnlitMaterial
{
    UnlitPins evaluate(MaterialInput input)
    {
        UnlitPins pins;
        pins.color = mul(parameters.rows, parameters.after);
        pins.alpha = 1.0;
        return pins;
    }
}

export struct Material : IUnlitMaterial = MatrixRows;
