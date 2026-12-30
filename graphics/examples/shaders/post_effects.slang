// Spec: example-post-effects. Behaviour changes go through it.
// The post effects example's full-screen draws: the bright pass, one direction of the blur, and tone mapping. Every one
// is drawn with vertexMain, as 3 vertices with no vertex buffer.

// The renderer's Frame group (set 0, binding 0): rotation (a, b, c, d) pre-rotates the frame to the swap chain, and is
// the identity when drawing to a texture.
struct FrameData {
    float4 rotation;
};

// What each entry reads: brightMain x the threshold; blurMain xy the step between samples in (u, v); toneMapMain x the
// exposure and y the bloom strength. Unused parts are 0.
struct PushData {
    float4 values;
};

[[vk::binding(0, 0)]] ConstantBuffer<FrameData> frame;
[[vk::push_constant]] ConstantBuffer<PushData> push;
[[vk::binding(0, 2)]] SamplerState effectSampler;
[[vk::binding(1, 2)]] Texture2D<float4> source;        // the texture an effect reads; the scene for tone mapping
[[vk::binding(2, 2)]] Texture2D<float4> bloomTexture;  // tone mapping only

struct VertexOutput {
    float4 position : SV_Position;
    float2 uv : TEXCOORD0;
};

// One triangle covering the target: (u, v) is (0, 0) at its top left and (1, 1) at its bottom right, the parts of the
// triangle outside it being clipped. SV_VulkanVertexID is the raw vertex index, as in the renderer's sprite shader.
[shader("vertex")]
VertexOutput vertexMain(uint vertexId : SV_VulkanVertexID) {
    VertexOutput output;
    output.uv = float2((vertexId << 1) & 2, vertexId & 2);
    const float2 clip = output.uv * 2.0 - 1.0;
    const float4 r = frame.rotation;
    output.position = float4(r.x * clip.x + r.y * clip.y, r.z * clip.x + r.w * clip.y, 0.0, 1.0);
    return output;
}

// What of a colour is above the threshold, keeping its hue: scaled by how far its largest component is above it.
[shader("fragment")]
float4 brightMain(VertexOutput input) : SV_Target {
    const float3 colour = source.Sample(effectSampler, input.uv).rgb;
    const float largest = max(colour.r, max(colour.g, colour.b));
    return float4(colour * (max(largest - push.values.x, 0.0) / max(largest, 0.0001)), 1.0);
}

// A Gaussian of 9 samples along the step, its weights exp(-k * k / 8) scaled to sum to 1.
[shader("fragment")]
float4 blurMain(VertexOutput input) : SV_Target {
    float3 sum = float3(0.0, 0.0, 0.0);
    float total = 0.0;
    for (int k = -4; k <= 4; ++k) {
        const float weight = exp(-float(k * k) / 8.0);
        sum += weight * source.Sample(effectSampler, input.uv + float(k) * push.values.xy).rgb;
        total += weight;
    }
    return float4(sum / total, 1.0);
}

float encodeSrgb(float x) {
    return x <= 0.0031308 ? 12.92 * x : 1.055 * pow(x, 1.0 / 2.4) - 0.055;
}

// Exposure brings any brightness into 0 to 1, and the result is sRGB encoded here because the swap chain stores the
// values as they are given.
[shader("fragment")]
float4 toneMapMain(VertexOutput input) : SV_Target {
    const float3 light = source.Sample(effectSampler, input.uv).rgb
                         + push.values.y * bloomTexture.Sample(effectSampler, input.uv).rgb;
    const float3 mapped = 1.0 - exp(-push.values.x * light);
    return float4(encodeSrgb(mapped.r), encodeSrgb(mapped.g), encodeSrgb(mapped.b), 1.0);
}
