// Spec: material-build. Behaviour changes go through it.
// A test-only shading model, given to ngen_compile_material by path as a game's model would be: its colour is its
// material's, darkened where the normal faces down.
module test_model;

import shading;

public struct TestModelPins
{
    public float3 color;
}

public interface ITestModelMaterial
{
    public TestModelPins evaluate(MaterialInput input);
}

extern struct Material : ITestModelMaterial;

struct TestModel : IShadingModel
{
    typealias Surface = TestModelPins;
    static const uint kId = 2;
    static const bool kDeferrable = false;

    TestModelPins evaluate(MaterialInput input)
    {
        Material material;
        return material.evaluate(input);
    }

    float alphaOf(TestModelPins pins)
    {
        return 1.0;
    }

    float3 shade(TestModelPins pins, MaterialInput input, LightSetData lights, float opacity)
    {
        return pins.color * (0.75 + 0.25 * input.worldNormal.y) * opacity;
    }
}

export struct Model : IShadingModel = TestModel;
