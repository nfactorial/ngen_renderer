// Spec: rhi-vulkan. Behaviour changes go through it.
// The ngen_rhi_vulkan tests' storage buffer array shader: positions in, the colour of the storage buffer a push constant
// picks out of an array of two.

struct PushData {
    uint element;
};

[[vk::binding(0, 0)]] StructuredBuffer<float4> colors[2];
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
    // Slang does not declare this itself. Vulkan requires it to pick from an array of storage buffers at run time,
    // and with it declared, validation reports a device made without the feature.
    spirv_asm { OpCapability StorageBufferArrayDynamicIndexing; };
    return colors[push.element][0];
}
