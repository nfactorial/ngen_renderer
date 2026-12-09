// Spec: material. Behaviour changes go through it.
//
// The Standard (metallic-roughness) shading model. Until lights exist it outputs its emitted and base colour. A
// material for it imports `standard` and ends with `export struct Material : IStandardMaterial = <its type>;`.
module standard;

import shading;

// normal is in tangent space, (0, 0, 1) for a flat surface; roughness and metalness are from 0 to 1.
public struct StandardPins
{
    public float3 albedo;
    public float alpha;
    public float3 normal;
    public float roughness;
    public float metalness;
    public float3 emissive;
}

public interface IStandardMaterial
{
    public StandardPins evaluate(MaterialInput input);
}

extern struct Material : IStandardMaterial;

struct Standard : IShadingModel
{
    float4 shade(MaterialInput input)
    {
        Material material;
        const StandardPins pins = material.evaluate(input);
        return float4(pins.albedo + pins.emissive, pins.alpha);
    }
}

export struct Model : IShadingModel = Standard;
