// Spec: renderer. Behaviour changes go through it.
//
// The sprite path's shader. One instance is one sprite, drawn as a triangle strip of 4 vertices: vertex v is
// corner (v & 1, v >> 1) of the sprite's rectangle. Set numbers are BindingSlot values: Frame is set 0, Material is
// set 2.

struct PushData {
    float2 targetSize; // the target's width and height in pixels, or the window's for the main stage list, 8 bytes
};

struct FrameData {
    // (a, b, c, d): clip (x, y) is drawn at (a*x + b*y, c*x + d*y), pre-rotating to the swap chain, or the identity when
    // drawing to a texture.
    float4 rotation;
};

[[vk::push_constant]] ConstantBuffer<PushData> push;
[[vk::binding(0, 0)]] ConstantBuffer<FrameData> frame;
[[vk::binding(0, 2)]] Texture2D<float4> spriteTexture;
[[vk::binding(1, 2)]] SamplerState spriteSampler;

struct InstanceInput {
    [[vk::location(0)]] float4 positionSize : POSITION; // position (x, y) and size (z, w) in pixels
    [[vk::location(1)]] float4 uv : TEXCOORD0;          // (u0, v0, u1, v1)
    [[vk::location(2)]] float4 tint : COLOR0;
};

struct VertexOutput {
    float4 position : SV_Position;
    float2 uv : TEXCOORD0;
    float4 tint : COLOR0;
};

// SV_VulkanVertexID is the raw vertex index: SV_VertexID would subtract the base vertex and need the DrawParameters
// capability, which a Vulkan 1.1 device only has with an optional feature.
[shader("vertex")]
VertexOutput vertexMain(InstanceInput instance, uint vertexId : SV_VulkanVertexID) {
    const float2 corner = float2(vertexId & 1, vertexId >> 1);
    const float2 pixel = instance.positionSize.xy + corner * instance.positionSize.zw;

    VertexOutput output;
    const float2 clip = pixel / push.targetSize * 2.0 - 1.0;
    const float4 r = frame.rotation;
    output.position = float4(r.x * clip.x + r.y * clip.y, r.z * clip.x + r.w * clip.y, 0.0, 1.0);
    output.uv = instance.uv.xy + corner * (instance.uv.zw - instance.uv.xy);
    output.tint = instance.tint;
    return output;
}

[shader("fragment")]
float4 fragmentMain(VertexOutput input) : SV_Target {
    return spriteTexture.Sample(spriteSampler, input.uv) * input.tint;
}
