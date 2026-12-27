// Spec: material-build. Behaviour changes go through it.
// A test material for the Standard model with no bound resources: its pins come from the surface point alone.
import shading;
import standard;

struct StandardPlain : IStandardMaterial
{
    StandardPins evaluate(MaterialInput input)
    {
        StandardPins pins;
        pins.albedo = input.worldNormal * 0.5 + 0.5;
        pins.alpha = 1.0;
        pins.normal = float3(0.0, 0.0, 1.0);
        pins.roughness = 0.5;
        pins.metalness = 0.0;
        pins.emissive = float3(input.uv0, input.worldTangent.w * 0.25 + 0.25) * 0.1;
        return pins;
    }
}

export struct Material : IStandardMaterial = StandardPlain;
