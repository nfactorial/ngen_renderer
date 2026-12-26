// Spec: rhi-vulkan. Behaviour changes go through it.
// The ngen_rhi_vulkan tests' every-kind shader: positions in, the sum of a colour from a uniform buffer, a storage
// buffer, a texel buffer and one element of an array of textures out, the element picked by a push constant.

struct ColorData {
    float4 color;
};

struct PushData {
    uint element;
};

[[vk::binding(0, 0)]] ConstantBuffer<ColorData> uniformColor;
[[vk::binding(1, 0)]] StructuredBuffer<float4> storageColor;
[[vk::binding(2, 0)]] Buffer<float4> texelColor;
[[vk::binding(3, 0)]] Texture2D<float4> textures[3];
[[vk::binding(4, 0)]] SamplerState textureSampler;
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
    // Slang does not declare this itself. Vulkan requires it to pick from an array of textures at run time, and with it
    // declared, validation reports a device made without the feature.
    spirv_asm { OpCapability SampledImageArrayDynamicIndexing; };
    return uniformColor.color + storageColor[0] + texelColor[0] +
           textures[push.element].Sample(textureSampler, float2(0.5, 0.5));
}
