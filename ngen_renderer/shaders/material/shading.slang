// Spec: material. Behaviour changes go through it.
//
// What every shading model and material imports: the surface point a material reads, and the interface a shading
// model provides. A shading model module declares `extern struct Material : I<Model>Material;` and ends with
// `export struct Model : IShadingModel = <its type>;`; ngen_compile_material links it with forward.slang.
module shading;

__exported import lighting;

// The interpolated surface point, in world space. worldNormal is unit length; worldTangent.xyz is unit length and
// worldTangent.w is the bitangent's sign. viewDirection is unit length, from the surface point towards the camera; it
// is the surface normal when the camera is at the surface point.
public struct MaterialInput
{
    public float3 worldPosition;
    public float3 worldNormal;
    public float4 worldTangent;
    public float2 uv;
    public float3 viewDirection;
}

// A shading model's identity, besides how it shades. Surface is the struct its materials output (its pins). kId is from
// 0 to 15, because a G-buffer stores it in four stencil bits, and unique among the models a game links; ngen's models
// take 0 and 1, a game's 2 to 15. kDeferrable is false when the model's surface cannot be stored in a G-buffer or the
// model does its own lighting, so it can only be drawn forward.
public interface IShadingModel
{
    associatedtype Surface;
    static const uint kId;
    static const bool kDeferrable;

    // The colour and alpha of a surface point; `lights` is the mesh's light set, for lighting's sumLights.
    public float4 shade(MaterialInput input, LightSetData lights);
}
