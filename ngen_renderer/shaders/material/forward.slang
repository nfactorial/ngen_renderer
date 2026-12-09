// Spec: material. Behaviour changes go through it.
//
// ngen's mesh shader, linked by ngen_compile_material with a shading model and a material. Set numbers are
// BindingSlot values: the Frame group (set 0) holds the frame's rotation (a, b, c, d), which turns clip (x, y) into
// (a*x + b*y, c*x + d*y); the camera group (set 1) holds the view then the projection; the push constants hold the
// mesh's world matrix. A material declares its own values in set 2: its parameter block at binding 0, texture i at
// binding 1 + 2i and its sampler at 2 + 2i. Matrices are column-major, so mul(M, p) transforms a column vector.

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
}

struct MeshData
{
    column_major float4x4 world;
}

[[vk::binding(0, 0)]] ConstantBuffer<FrameData> frame;
[[vk::binding(0, 1)]] ConstantBuffer<CameraData> camera;
[[vk::push_constant]] ConstantBuffer<MeshData> mesh;

// Every material's vertex layout: one interleaved binding of stride 48.
struct VertexInput
{
    [[vk::location(0)]] float3 position : POSITION;
    [[vk::location(1)]] float3 normal : NORMAL;
    [[vk::location(2)]] float4 tangent : TANGENT; // xyz, and the bitangent's sign in w
    [[vk::location(3)]] float2 uv : TEXCOORD0;
}

struct VertexOutput
{
    float4 position : SV_Position;
    float3 worldPosition : POSITION;
    float3 worldNormal : NORMAL;
    float4 worldTangent : TANGENT;
    float2 uv : TEXCOORD0;
}

// The normal and tangent are transformed as directions by the world matrix itself, which is correct only for worlds
// with uniform scale.
[shader("vertex")]
VertexOutput vertexMain(VertexInput input)
{
    const float4 world = mul(mesh.world, float4(input.position, 1.0));
    const float4 clip = mul(camera.projection, mul(camera.view, world));
    const float4 r = frame.rotation;

    VertexOutput output;
    output.position = float4(r.x * clip.x + r.y * clip.y, r.z * clip.x + r.w * clip.y, clip.z, clip.w);
    output.worldPosition = world.xyz;
    output.worldNormal = normalize(mul(mesh.world, float4(input.normal, 0.0)).xyz);
    output.worldTangent = float4(normalize(mul(mesh.world, float4(input.tangent.xyz, 0.0)).xyz), input.tangent.w);
    output.uv = input.uv;
    return output;
}

[shader("fragment")]
float4 fragmentMain(VertexOutput vertex) : SV_Target
{
    // Interpolation shortens the normal and tangent, so they are made unit length again.
    MaterialInput input;
    input.worldPosition = vertex.worldPosition;
    input.worldNormal = normalize(vertex.worldNormal);
    input.worldTangent = float4(normalize(vertex.worldTangent.xyz), vertex.worldTangent.w);
    input.uv = vertex.uv;

    Model model;
    return model.shade(input);
}
