// Spec: rhi-vulkan. Behaviour changes go through it.
// The ngen_rhi_vulkan tests' uniform colour shader: positions in, the colour of the Frame group's uniform buffer out,
// so what a bind group entry covers can be read back.

struct ColorData {
    float4 color;
};

[[vk::binding(0, 0)]] ConstantBuffer<ColorData> frame;

struct VertexInput {
    float3 position : POSITION; // location 0
};

[shader("vertex")]
float4 vertexMain(VertexInput input) : SV_Position {
    return float4(input.position, 1.0);
}

[shader("fragment")]
float4 fragmentMain() : SV_Target {
    return frame.color;
}
