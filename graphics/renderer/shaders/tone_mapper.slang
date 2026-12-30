// Spec: tone-mapper. Behaviour changes go through it.
//
// The tone mapper's shader: a texture drawn over an area of the target, as a triangle strip of 4 vertices with no vertex
// buffer, through a fitted ACES filmic curve. Set numbers are BindingSlot values: Frame is set 0, Material is set 2.

struct PushData {
    // The area drawn: x and y of its top-left corner, then its width and height, as fractions of the target's from its
    // top left.
    float4 area;
};

// The renderer's Frame group: (a, b, c, d), clip (x, y) is drawn at (a*x + b*y, c*x + d*y), pre-rotating to the swap
// chain, or the identity when drawing to a texture.
struct FrameData {
    float4 rotation;
};

[[vk::push_constant]] ConstantBuffer<PushData> push;
[[vk::binding(0, 0)]] ConstantBuffer<FrameData> frame;
[[vk::binding(0, 2)]] SamplerState sourceSampler;
[[vk::binding(1, 2)]] Texture2D<float4> source; // the high-dynamic-range colours, already exposed

struct VertexOutput {
    float4 position : SV_Position;
    float2 uv : TEXCOORD0;
};

// Vertex v is corner (v & 1, v >> 1) of the area. SV_VulkanVertexID is the raw vertex index: SV_VertexID would subtract
// the base vertex and need the DrawParameters capability, which a Vulkan 1.1 device only has with an optional feature.
[shader("vertex")]
VertexOutput vertexMain(uint vertexId : SV_VulkanVertexID) {
    const float2 corner = float2(vertexId & 1, vertexId >> 1);
    const float2 clip = (push.area.xy + corner * push.area.zw) * 2.0 - 1.0;

    VertexOutput output;
    const float4 r = frame.rotation;
    output.position = float4(r.x * clip.x + r.y * clip.y, r.z * clip.x + r.w * clip.y, 0.0, 1.0);
    output.uv = corner;
    return output;
}

// The fit's input and output matrices, written row by row: mul(M, v) multiplies the column vector v by the rows.
static const float3x3 kInput = float3x3(
    0.59719, 0.35458, 0.04823,
    0.07600, 0.90834, 0.01566,
    0.02840, 0.13383, 0.83777);
static const float3x3 kOutput = float3x3(
     1.60475, -0.53108, -0.07367,
    -0.10208,  1.10813, -0.00605,
    -0.00327, -0.07276,  1.07602);

float encodeSrgb(float v) {
    return v <= 0.0031308 ? 12.92 * v : 1.055 * pow(v, 1.0 / 2.4) - 0.055;
}

// The result is sRGB encoded here because the targets store the values as they are given.
[shader("fragment")]
float4 fragmentMain(VertexOutput input) : SV_Target {
    // The division is there because the fit alone darkens mid-grey to about 0.6 of its value.
    const float3 x = mul(kInput, source.Sample(sourceSampler, input.uv).rgb / 0.6);
    const float3 y = (x * (x + 0.0245786) - 0.000090537) / (x * (0.983729 * x + 0.4329510) + 0.238081);
    const float3 mapped = saturate(mul(kOutput, y));
    return float4(encodeSrgb(mapped.r), encodeSrgb(mapped.g), encodeSrgb(mapped.b), 1.0);
}
