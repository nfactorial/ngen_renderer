// Spec: material. Behaviour changes go through it.
//
// What every shading model and material imports: the surface point a material reads, and the interface a shading
// model provides. A shading model module declares `extern struct Material : I<Model>Material;` and ends with
// `export struct Model : IShadingModel = <its type>;`; ngen_compile_material links it with forward.slang.
module shading;

__exported import lighting;

// The interpolated surface point, in world space, on the side being drawn. worldNormal is unit length;
// worldTangent.xyz is unit length and worldTangent.w is the bitangent's sign. viewDirection is unit length, from the
// surface point towards the camera; it is the front face's normal when the camera is at the surface point. uv1 is the
// mesh's second UV set, or uv0 when it has one set.
public struct MaterialInput
{
    public float3 worldPosition;
    public float3 worldNormal;
    public float4 worldTangent;
    public float2 uv0;
    public float2 uv1;
    public float3 viewDirection;
}

// A shading model: its identity, and its three steps from a surface point to a colour, apart so that forward.slang can
// act between them. Surface is the struct its materials output (its pins). kId is from 0 to 15, because a G-buffer
// stores it in four stencil bits, and unique among the models a game links; ngen's models take 0 and 1, a game's 2 to
// 15. kDeferrable is false when the model's surface cannot be stored in a G-buffer or the model does its own lighting,
// so it can only be drawn forward.
public interface IShadingModel
{
    associatedtype Surface;
    static const uint kId;
    static const bool kDeferrable;

    // The surface the model's material outputs at a point.
    public Surface evaluate(MaterialInput input);

    // That surface's alpha.
    public float alphaOf(Surface surface);

    // That surface's colour, scaled by the view's exposure: what `sumLights` and `ambientLight` give is scaled already,
    // and a model multiplies any other light it adds by `lighting`'s `exposure()`. `lights` is the mesh's light set,
    // for lighting's sumLights. `opacity`, from 0 to 1, scales the light the surface scatters diffusely, and not what
    // it reflects or emits; a model with no such split scales its whole colour.
    public float3 shade(Surface surface, MaterialInput input, LightSetData lights, float opacity);
}
