// Spec: example. Behaviour changes go through it.
// The ngen_rhi_vulkan tests' shader of two fragment entries: positions in, one flat colour out, orange or blue by the
// entry the pipeline names.

struct VertexInput {
    float3 position : POSITION; // location 0
};

struct VertexOutput {
    float4 position : SV_Position;
};

[shader("vertex")]
VertexOutput vertexMain(VertexInput input) {
    VertexOutput output;
    output.position = float4(input.position, 1.0);
    return output;
}

[shader("fragment")]
float4 fragmentOrange() : SV_Target {
    return float4(1.0, 0.5, 0.0, 1.0);
}

[shader("fragment")]
float4 fragmentBlue() : SV_Target {
    return float4(0.0, 0.0, 1.0, 1.0);
}
