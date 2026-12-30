// Spec: rhi-vulkan. Behaviour changes go through it.
// The ngen_rhi_vulkan tests' shader for an array of cube textures: positions in, the texture sampled at the push
// constants' coordinate out.

struct PushData {
    float4 coordinate;
};

[[vk::binding(0, 0)]] TextureCubeArray<float4> sampled;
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
float4 fragmentMain() : SV_Target {
    return sampled.Sample(textureSampler, push.coordinate);
}
