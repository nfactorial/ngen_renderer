// Spec: example-triangle. Behaviour changes go through it.
// Vertex-coloured triangle. Both stages live in one module; the pipeline selects them by entry point name.

// The renderer's Frame group (set 0, binding 0): rotation (a, b, c, d) pre-rotates the frame to the swap chain.
struct FrameData {
    float4 rotation;
};

[[vk::binding(0, 0)]] ConstantBuffer<FrameData> frame;

struct VertexInput {
    float2 position : POSITION;     // location 0
    float3 color    : COLOR;        // location 1
};

struct VertexOutput {
    float4 position : SV_Position;
    float3 color    : COLOR;
};

[shader("vertex")]
VertexOutput vertexMain(VertexInput input) {
    VertexOutput output;
    const float4 r = frame.rotation;
    output.position = float4(r.x * input.position.x + r.y * input.position.y,
                             r.z * input.position.x + r.w * input.position.y, 0.0, 1.0);
    output.color = input.color;
    return output;
}

[shader("fragment")]
float4 fragmentMain(VertexOutput input) : SV_Target {
    return float4(input.color, 1.0);
}
