// SPDX-License-Identifier: Apache-2.0

#pragma once

// Where walls and rooms meet in plan, for compile (compile.hpp): which of a room's sides lie on a
// drawn wall's face.

#include <cs/geom/mesh.hpp>
#include <cs/geom/walls.hpp>

#include <glm/vec2.hpp>

#include <array>
#include <memory>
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
    double height_m = 0.0;    // the wall's: the face stands from z = 0 to here
};

// Faces A and B of a wall geom built, as `mesh` (its mesh) reaches.
std::array<FaceInPlan, 2> faces_in_plan(const geom::Wall& wall, const geom::WallMesh& mesh);

// The thresholds of the wall's openings that reach the floor (a sill within 1e-9 m of it, as
// geom takes it): for each, a rectangle at z = 0 from face to face across the opening's width,
// facing up, with UVs (x, y) in metres. Without them the floors of the rooms on either side stop
// at the wall's faces and leave a hole under the doorway. An opening whose middle lies inside one
// of `floors` (outlines of floors at z = 0) has none: that floor runs under it already, as under
// a free-standing wall in a room.
geom::Mesh thresholds(const geom::Wall& wall, std::span<const std::vector<glm::dvec2>> floors);

// A room's outline with its sides cut where wall faces begin or end along them, and for each
// side of the result whether a face stands for it: it lies on the face (within
// on_face_tolerance_m of its line and of its reach along it), the face looks into the room, and
// the face stands from the floor to the ceiling or beyond, so that leaving the side out opens no
// gap. A side covered by two walls end to end, or only partly by one, is cut so that the walls
// stand for their stretches and the rest keeps its quad. Where the cuts would make the outline
// longer than geom::max_outline_points, sides are not cut, and only one wholly on a face is left
// to it.
struct RoomSides {
    std::vector<glm::dvec2> outline_m; // the outline, with points added in its sides
    std::unique_ptr<bool[]> on_wall;   // one for each side of outline_m
    bool any_on_wall = false;
};
RoomSides room_sides(std::span<const FaceInPlan> faces, std::span<const glm::dvec2> outline_m,
                     double floor_z_m, double ceiling_z_m);

} // namespace cs::world::detail
