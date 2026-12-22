// Spec: material. Behaviour changes go through it.
// A test-only shader that writes the constants of the shading model linked as `Model`, as forward.slang sees that
// type, so the SPIR-V shows what survived link-time specialisation. Each is offset to a value no other constant in
// the shader has: kId + 7000, and 8001 or 8000 for kDeferrable true or false.
import shading;

extern struct Model : IShadingModel;

[[vk::binding(0, 0)]] RWStructuredBuffer<uint> constants;

[shader("compute")]
[numthreads(1, 1, 1)]
void probeMain()
{
    constants[0] = 7000 + Model.kId;
    constants[1] = Model.kDeferrable ? 8001 : 8000;
}
