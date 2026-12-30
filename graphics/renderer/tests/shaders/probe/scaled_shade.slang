// Spec: material. Behaviour changes go through it.
// A test-only fragment shader, linked with a shading model and a material in place of forward.slang, so that a gpu test
// can read a colour above what the image holds. It shades a surface point that faces +z, seen head on, under the mesh's
// light set, and writes the colour over 131008, where 65504 reads as 0.5. The alpha written is 1 when every channel is
// exactly 65504, which the colour's 8 bits cannot tell, and 0 otherwise.
import mesh;
import shading;

extern struct Model : IShadingModel;

[shader("fragment")]
float4 fragmentMain() : SV_Target
{
    MaterialInput input;
    input.worldPosition = float3(0.0, 0.0, 0.0);
    input.worldNormal = float3(0.0, 0.0, 1.0);
    input.worldTangent = float4(1.0, 0.0, 0.0, 1.0);
    input.uv0 = float2(0.0, 0.0);
    input.uv1 = float2(0.0, 0.0);
    input.viewDirection = float3(0.0, 0.0, 1.0);

    Model model;
    const float3 color = model.shade(model.evaluate(input), input, meshData().lights, 1.0);
    return float4(color / 131008.0, all(color == float3(65504.0)) ? 1.0 : 0.0);
}
