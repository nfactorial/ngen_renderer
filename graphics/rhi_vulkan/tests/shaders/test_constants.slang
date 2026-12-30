// The ngen_rhi_vulkan tests' specialization constant shader: positions in, a colour made from a uint, a float and a
// bool constant out, so a pipeline can be given values for them.
// Red and blue are the fragment stage's shade and green is the vertex stage's: both read constant 0, so what each stage
// was given can be told apart.

[[vk::constant_id(0)]] const uint kShade = 1;
[[vk::constant_id(1)]] const float kAlpha = 1.0;
[[vk::constant_id(2)]] const bool kInvert = false;

struct VertexInput {
    float3 position : POSITION; // location 0
};

struct VertexOutput {
    float4 position : SV_Position;
    float vertexShade : VERTEX_SHADE;
};

[shader("vertex")]
VertexOutput vertexMain(VertexInput input) {
    VertexOutput output;
    output.position = float4(input.position, 1.0);
    output.vertexShade = float(kShade) / 4.0;
    return output;
}

[shader("fragment")]
float4 fragmentMain(VertexOutput input) : SV_Target {
    const float shade = float(kShade) / 4.0;
    const float fragmentShade = kInvert ? 1.0 - shade : shade;
    return float4(fragmentShade, input.vertexShade, fragmentShade, kAlpha);
}
