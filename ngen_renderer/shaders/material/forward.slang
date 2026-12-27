// Spec: material. Behaviour changes go through it.
//
// ngen's mesh shader, linked by ngen_compile_material with a shading model and a material. Set numbers are
// BindingSlot values: the Frame group (set 0) holds the frame's rotation (a, b, c, d), which turns clip (x, y) into
// (a*x + b*y, c*x + d*y), and, at binding 1, the light pool that `lighting` declares; the camera group (set 1) holds
// the view, the projection, then the camera's world position; the mesh's world matrix and light set are read through
// `mesh`'s meshData(). A material declares its own parameters, values and resources alike, as one
// ParameterBlock at set 2: Slang puts the values, when it has any, at binding 0 and the resources after them in
// declaration order, one binding for each field, an array included: field i at 1 + i with values and i without.
// Matrices are column-major, so mul(M, p) transforms a column vector.
//
// How a pixel uses its alpha is set by three specialization constants, so one SPIR-V serves every blend mode; their
// defaults draw opaque. material_reflection_check.cmake knows them by name and id.

import mesh;
import shading;

extern struct Model : IShadingModel;

struct FrameData
{
    float4 rotation;
}

struct CameraData
{
    column_major float4x4 view;
    column_major float4x4 projection;
    float4 position;
}

[[vk::binding(0, 0)]] ConstantBuffer<FrameData> frame;
[[vk::binding(0, 1)]] ConstantBuffer<CameraData> camera;

// 0 keeps every pixel, 1 discards those whose alpha is below the cutoff, and 2 outputs coverage for alpha-to-coverage.
[[vk::constant_id(0)]] const uint alphaTest = 0;
[[vk::constant_id(1)]] const float alphaCutoff = 0.5;
// The surface's alpha fades it: it is the shading model's opacity, and the alpha written.
[[vk::constant_id(2)]] const bool alphaFades = false;

// The vertex inputs of every material: one interleaved binding, of stride 48 with one UV set and 56 with two. With one,
// location 4 is fed uv0's bytes, so this shader serves both layouts.
struct VertexInput
{
    [[vk::location(0)]] float3 position : POSITION;
    [[vk::location(1)]] float3 normal : NORMAL;
    [[vk::location(2)]] float4 tangent : TANGENT; // xyz, and the bitangent's sign in w
    [[vk::location(3)]] float2 uv0 : TEXCOORD0;
    [[vk::location(4)]] float2 uv1 : TEXCOORD1;
}

struct VertexOutput
{
    float4 position : SV_Position;
    float3 worldPosition : POSITION;
    float3 worldNormal : NORMAL;
    float4 worldTangent : TANGENT;
    float2 uv0 : TEXCOORD0;
    float2 uv1 : TEXCOORD1;
}

// The normal and tangent are transformed as directions by the world matrix itself, which is correct only for worlds
// with uniform scale.
[shader("vertex")]
VertexOutput vertexMain(VertexInput input)
{
    const column_major float4x4 meshWorld = meshData().world;
    const float4 world = mul(meshWorld, float4(input.position, 1.0));
    const float4 clip = mul(camera.projection, mul(camera.view, world));
    const float4 r = frame.rotation;

    VertexOutput output;
    output.position = float4(r.x * clip.x + r.y * clip.y, r.z * clip.x + r.w * clip.y, clip.z, clip.w);
    output.worldPosition = world.xyz;
    output.worldNormal = normalize(mul(meshWorld, float4(input.normal, 0.0)).xyz);
    output.worldTangent = float4(normalize(mul(meshWorld,float4(input.tangent.xyz, 0.0)).xyz), input.tangent.w);
    output.uv0 = input.uv0;
    output.uv1 = input.uv1;
    return output;
}

[shader("fragment")]
float4 fragmentMain(VertexOutput vertex, bool isFrontFace : SV_IsFrontFace) : SV_Target
{
    // Interpolation shortens the normal and tangent, so they are made unit length again.
    MaterialInput input;
    input.worldPosition = vertex.worldPosition;
    input.worldNormal = normalize(vertex.worldNormal);
    input.worldTangent = float4(normalize(vertex.worldTangent.xyz), vertex.worldTangent.w);
    input.uv0 = vertex.uv0;
    input.uv1 = vertex.uv1;
    // The unit normal stands in when the camera is at the surface point, where the direction is undefined.
    const float3 toCamera = camera.position.xyz - vertex.worldPosition;
    const float distance = length(toCamera);
    input.viewDirection = distance > 0.0 ? toCamera / distance : input.worldNormal;

    // A back face is shaded as the side the viewer sees. Negating the tangent's sign with the rest negates the bitangent,
    // cross(N, T) * w, so a normal built from all three is exactly reversed.
    if (!isFrontFace)
    {
        input.worldNormal = -input.worldNormal;
        input.worldTangent = -input.worldTangent;
    }

    Model model;
    const Model.Surface surface = model.evaluate(input);
    const float alpha = model.alphaOf(surface);
    // Taken before any discard, because a discarded pixel gives its neighbours no derivative.
    const float alphaWidth = fwidth(alpha);
    const float opacity = alphaFades ? alpha : 1.0;
    float outputAlpha = opacity;

    // The pixels cut away are discarded before they are lit.
    if (alphaTest == 1)
    {
        if (alpha < alphaCutoff)
        {
            discard;
        }
    }
    else if (alphaTest == 2)
    {
        // The alpha's edge is sharpened to one pixel wide, whatever the texture's scale.
        const float coverage = saturate((alpha - alphaCutoff) / max(alphaWidth, 1e-4) + 0.5);
        if (coverage == 0.0)
        {
            discard;
        }
        outputAlpha = coverage;
    }

    return float4(model.shade(surface, input, meshData().lights, opacity), outputAlpha);
}
