// SPDX-License-Identifier: Apache-2.0
//
// The scene's vertices and instances as cs/gpu/scene.hpp lays them out, for the passes that read
// them through their device addresses (standard.slang, shadow.slang). Written with scalars and
// float4s only, so that every offset is the C++ one under any layout rule: Vertex's two float3s
// would not be, under std430.

module scene;

public struct Vertex {
    public float px, py, pz; // position_m
    public float nx, ny, nz; // normal
    public float u, v;
};

public struct InstanceData {
    public float4 transform[4]; // columns: the mesh's coordinates to the world
    public uint mesh;
    public uint material;
    public uint first_index;
    public uint vertex_offset;
};

// A vertex's position in the world, in metres.
public float3 world_position(InstanceData object, Vertex v) {
    return (object.transform[0] * v.px + object.transform[1] * v.py + object.transform[2] * v.pz +
            object.transform[3]).xyz;
}
