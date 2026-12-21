// Spec: material. Behaviour changes go through it.
//
// A mesh's per-draw data: its world matrix and its light set. It is the mesh's push constants, declared here and read
// only through meshData(), so where the data lives can change in this one place. The size is frozen at 112 bytes,
// because MaterialStore makes every pipeline with a pushConstantSize of 112.
module mesh;

import lighting;

// 112 bytes: world at offset 0, lights at 64.
public struct MeshData
{
    public column_major float4x4 world;
    public LightSetData lights;
}

[[vk::push_constant]] ConstantBuffer<MeshData> meshConstants;

public MeshData meshData()
{
    return meshConstants;
}
