// Spec: material-build. Behaviour changes go through it.
// A test material for the test-only shading model in ../models, with a parameter block and no textures.
import shading;
import test_model;

struct Parameters
{
    float4 colour;
}

[[vk::binding(0, 2)]] ParameterBlock<Parameters> parameters;

struct TestModelMaterial : ITestModelMaterial
{
    TestModelPins evaluate(MaterialInput input)
    {
        TestModelPins pins;
        pins.color = parameters.colour.rgb;
        return pins;
    }
}

export struct Material : ITestModelMaterial = TestModelMaterial;
