// SPDX-License-Identifier: Apache-2.0

#pragma once

// Where walls and rooms meet in plan, for compile (compile.hpp): which of a room's sides lie on a
// drawn wall's face, and the room's walls without them.

#include <cs/geom/mesh.hpp>
#include <cs/geom/walls.hpp>

#include <glm/vec2.hpp>

#include <array>
#include <span>
#include <vector>

namespace cs::world::detail {

// A wall's face in plan: the line it lies on and how far along it the face reaches.
struct FaceInPlan {
    glm::dvec2 origin_m{0.0}; // the face's left end, seen facing it
    glm::dvec2 u{1.0, 0.0};   // unit: along the face, to the right seen facing it
    glm::dvec2 normal{0.0};   // unit: out of the face
    double from_m = 0.0;      // the least and greatest u of the face's mesh, which reach past
    double to_m = 0.0;        // 0 and the length into a joint, and fall short of them at one
};

// Faces A and B of a wall geom built, as `mesh` (its mesh) reaches.
std::array<FaceInPlan, 2> faces_in_plan(const geom::Wall& wall, const geom::WallMesh& mesh);

// Whether the side from a to b lies on one of the faces: both ends within on_face_tolerance_m
// (compile.hpp) of its line, and of its reach along it.
bool lies_on_a_face(std::span<const FaceInPlan> faces, glm::dvec2 a_m, glm::dvec2 b_m);

// geom::room_walls's mesh of `outline_m` without the sides i (from outline_m[i] to the next point)
// for which drop[i] is true. Its triangles are told apart by their corners, which room_walls takes
// from the outline bit for bit.
geom::Mesh without_sides(const geom::Mesh& room_walls, std::span<const glm::dvec2> outline_m,
                         const std::vector<bool>& drop);

} // namespace cs::world::detail
