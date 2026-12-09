// Spec: renderer. Behaviour changes go through it.
// The renderer gpu test's mesh shader: a flat-coloured mesh drawn through the renderer's groups and push constants.
// Set numbers are BindingSlot values: the Frame group (set 0) holds the frame's rotation (a, b, c, d), which turns
// clip (x, y) into (a*x + b*y, c*x + d*y); the camera group (set 1) holds the view then the projection; the push
// constants hold the mesh's world matrix. Matrices are column-major, so mul(M, p) transforms a column vector.

struct FrameData {
    float4 rotation;
};

struct CameraData {
    column_major float4x4 view;
    column_major float4x4 projection;
};

struct MeshData {
    column_major float4x4 world;
};

[[vk::binding(0, 0)]] ConstantBuffer<FrameData> frame;
[[vk::binding(0, 1)]] ConstantBuffer<CameraData> camera;
[[vk::push_constant]] ConstantBuffer<MeshData> mesh;

struct VertexInput {
    [[vk::location(0)]] float3 position : POSITION;
};

struct VertexOutput {
    float4 position : SV_Position;
};

[shader("vertex")]
VertexOutput vertexMain(VertexInput input) {
    const float4 clip = mul(camera.projection, mul(camera.view, mul(mesh.world, float4(input.position, 1.0))));
    const float4 r = frame.rotation;
    VertexOutput output;
    output.position = float4(r.x * clip.x + r.y * clip.y, r.z * clip.x + r.w * clip.y, clip.z, clip.w);
    return output;
}

[shader("fragment")]
float4 fragmentMain() : SV_Target {
    return float4(0.2, 0.6, 1.0, 1.0);
}
