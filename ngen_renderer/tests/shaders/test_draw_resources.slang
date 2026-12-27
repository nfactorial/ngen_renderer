// Spec: renderer. Behaviour changes go through it.
// The renderer gpu test's shader for a draw item with resources of its own: a triangle with no vertex buffer, whose
// fragment stage multiplies a sample of the item's group (set 2) by its push constants. The vertex stage applies the
// renderer's Frame group (set 0, binding 0), as test_frame.slang does.

struct FrameData {
    float4 rotation;
};

struct PushData {
    float4 tint;
};

[[vk::push_constant]] ConstantBuffer<PushData> push;
[[vk::binding(0, 0)]] ConstantBuffer<FrameData> frame;
[[vk::binding(0, 2)]] Texture2D<float4> itemTexture;
[[vk::binding(1, 2)]] SamplerState itemSampler;

struct VertexOutput {
    float4 position : SV_Position;
    float2 uv : TEXCOORD0;
};

// SV_VulkanVertexID as in sprite.slang: SV_VertexID would need the DrawParameters capability.
[shader("vertex")]
VertexOutput vertexMain(uint vertexId : SV_VulkanVertexID) {
    const float2 corner = float2(vertexId & 1, vertexId >> 1);
    const float2 clip = corner - 0.5;
    const float4 r = frame.rotation;
    VertexOutput output;
    output.position = float4(r.x * clip.x + r.y * clip.y, r.z * clip.x + r.w * clip.y, 0.0, 1.0);
    output.uv = corner;
    return output;
}

[shader("fragment")]
float4 fragmentMain(VertexOutput input) : SV_Target {
    return itemTexture.Sample(itemSampler, input.uv) * push.tint;
}
