// Spec: rhi-vulkan. Behaviour changes go through it.
// The ngen_rhi_vulkan tests' shader for showing a whole texture: positions in, the texture stretched over an image of
// the push constants' size out, so its top left is the image's top left whatever is drawn.

struct PushData {
    float4 imageSize;
};

[[vk::binding(0, 0)]] Texture2D<float4> sampled;
[[vk::binding(1, 0)]] SamplerState textureSampler;
[[vk::push_constant]] ConstantBuffer<PushData> push;

struct VertexInput {
    float3 position : POSITION; // location 0
};

[shader("vertex")]
float4 vertexMain(VertexInput input) : SV_Position {
    return float4(input.position, 1.0);
}

[shader("fragment")]
float4 fragmentMain(float4 position : SV_Position) : SV_Target {
    return sampled.Sample(textureSampler, position.xy / push.imageSize.xy);
}
