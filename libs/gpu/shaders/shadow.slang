// SPDX-License-Identifier: Apache-2.0
//
// The shadow pass (libs/gpu/include/cs/gpu/shadows.hpp): the depth of every instance of the scene
// seen from one light, into the light's tile of the shadow atlas. Depth only: there is no fragment
// shader, and the depth test keeps the nearest surface, whose reversed depth is the greatest.
//
// As in standard.slang, there is no vertex input: the vertices and instances are read through
// their device addresses, each instance one indexed draw whose vertexOffset is its mesh's first
// vertex and whose firstInstance its index.

struct Vertex {
    float px, py, pz; // position_m
    float nx, ny, nz; // normal
    float u, v;
};

struct InstanceData {
    float4 transform[4]; // columns: the mesh's coordinates to the world
    uint mesh;
    uint material;
    uint first_index;
    uint vertex_offset;
};

// cs::gpu's push constants for this pass: 80 bytes.
struct ShadowPush {
    // Columns: world to the light's clip space, x and y over the map's half extent, z the near
    // plane and w the distance along the beam, so that depth is near / distance.
    float4 light_projection[4];
    Vertex* vertices;
    InstanceData* instances;
};

[shader("vertex")]
float4 shadow_vertex(uint vertex : SV_VulkanVertexID, uint instance : SV_VulkanInstanceID,
                     uniform ShadowPush push) : SV_Position {
    const InstanceData object = push.instances[instance];
    const Vertex v = push.vertices[vertex];
    const float3 position_m = (object.transform[0] * v.px + object.transform[1] * v.py +
                               object.transform[2] * v.pz + object.transform[3]).xyz;
    return push.light_projection[0] * position_m.x + push.light_projection[1] * position_m.y +
           push.light_projection[2] * position_m.z + push.light_projection[3];
}
