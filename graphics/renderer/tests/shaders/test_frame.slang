// Spec: renderer. Behaviour changes go through it.
// The renderer gpu test's shader: a flat-coloured triangle whose vertex stage applies the renderer's Frame group
// (set 0, binding 0): rotation (a, b, c, d) turns clip (x, y) into (a*x + b*y, c*x + d*y).

struct FrameData {
    float4 rotation;
};

[[vk::binding(0, 0)]] ConstantBuffer<FrameData> frame;

struct VertexInput {
    float2 position : POSITION; // location 0
};

struct VertexOutput {
    float4 position : SV_Position;
};

[shader("vertex")]
VertexOutput vertexMain(VertexInput input) {
    const float4 r = frame.rotation;
    VertexOutput output;
    output.position = float4(r.x * input.position.x + r.y * input.position.y,
                             r.z * input.position.x + r.w * input.position.y, 0.0, 1.0);
    return output;
}

[shader("fragment")]
float4 fragmentMain() : SV_Target {
    return float4(1.0, 0.5, 0.0, 1.0);
}
