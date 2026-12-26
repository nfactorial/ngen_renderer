// Spec: material. Behaviour changes go through it.
// A test material for the Standard model that leaves its pins at their defaults: it sets its albedo, and its emissive
// only when a test gives one.
import shading;
import standard;

struct Parameters
{
    float4 albedo;   // rgb albedo, a unused
    float4 emissive; // rgb emissive, zero to leave the default
}

[[vk::binding(0, 2)]] ParameterBlock<Parameters> parameters;

struct StandardDefaults : IStandardMaterial
{
    StandardPins evaluate(MaterialInput input)
    {
        StandardPins pins;
        pins.albedo = parameters.albedo.rgb;
        if (any(parameters.emissive.rgb > 0.0))
        {
            pins.emissive = parameters.emissive.rgb;
        }
        return pins;
    }
}

export struct Material : IStandardMaterial = StandardDefaults;
