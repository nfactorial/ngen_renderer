// The ngen_rhi_vulkan tests' coverage shader: positions in, white with an alpha of a half out, so a pipeline with
// alpha-to-coverage covers half of each pixel's samples.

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
float4 fragmentMain() : SV_Target {
    return float4(1.0, 1.0, 1.0, 0.5);
}
