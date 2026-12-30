// The ngen_rhi_vulkan tests' textured shader: a quad's positions and texture coordinates in, scaled by the Frame
// group's uniform buffer and moved by the push constants in the vertex stage, then the Material group's texture
// sampled in the fragment stage. Set numbers are BindingSlot values: Frame is set 0, Material is set 2.

struct FrameData {
    float2 scale;
};

struct PushData {
    float2 offset; // 8 bytes
};

[[vk::binding(0, 0)]] ConstantBuffer<FrameData> frame;
[[vk::binding(0, 2)]] Texture2D<float4> materialTexture;
[[vk::binding(1, 2)]] SamplerState materialSampler;
[[vk::push_constant]] ConstantBuffer<PushData> push;

struct VertexInput {
    [[vk::location(0)]] float2 position : POSITION;
    [[vk::location(1)]] float2 uv : TEXCOORD;
};

struct VertexOutput {
    float4 position : SV_Position;
    float2 uv : TEXCOORD;
};

[shader("vertex")]
VertexOutput vertexMain(VertexInput input) {
    VertexOutput output;
    output.position = float4(input.position * frame.scale + push.offset, 0.0, 1.0);
    output.uv = input.uv;
    return output;
}

[shader("fragment")]
float4 fragmentMain(float2 uv : TEXCOORD) : SV_Target {
    return materialTexture.Sample(materialSampler, uv);
}
