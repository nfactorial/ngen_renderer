// Spec: lighting. Behaviour changes go through it.
// The lighting build test's fragment shader: a surface that implements ILitSurface (a Lambert response to a white
// surface) lit by a set pushed as constants, through sumLights and ambientLight.
import lighting;

struct TestSurface : ILitSurface
{
    float3 normal;

    float3 respond(LightSample light)
    {
        return light.radiance * saturate(dot(normal, light.direction));
    }
}

struct SetConstants
{
    LightSetData set;
}

[[vk::push_constant]] ConstantBuffer<SetConstants> constants;

struct Input
{
    float3 worldPosition : POSITION;
    float3 worldNormal : NORMAL;
}

[shader("fragment")]
float4 fragmentMain(Input input) : SV_Target
{
    TestSurface surface;
    surface.normal = normalize(input.worldNormal);
    return float4(ambientLight() + sumLights(surface, input.worldPosition, constants.set), 1.0);
}
