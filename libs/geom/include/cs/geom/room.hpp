// SPDX-License-Identifier: Apache-2.0

#pragma once

// The inside of a room: the surfaces a visitor sees. Conventions as in mesh.hpp.

#include <cs/geom/mesh.hpp>

#include <glm/vec2.hpp>

#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace cs::geom {

// The floor, ceiling and four walls of a box room width_m along x, depth_m along y and height_m
// high, from (0, 0, 0) to (width_m, depth_m, height_m): the outline (0, 0), (width_m, 0),
// (width_m, depth_m), (0, depth_m) anticlockwise, with the floor at z = 0, as in the skeleton
// scene. The normals face into the room, so the mesh is closed and its volume() is
// -width_m * depth_m * height_m.
//
// UVs are in metres: on the floor, (x, y); on the ceiling, which faces down, (x, depth_m - y); on
// each wall, the face's (u, v) of wall_face.hpp, which are the coordinates of face A of a wall
// standing outside that side of the outline, running anticlockwise.
//
// Throws std::invalid_argument if a size is not positive or not finite.
Mesh room_mesh(double width_m, double depth_m, double height_m);

// ---- Rooms of any outline (ADR 0008's Room) --------------------------------------------------
//
// An outline is the floor's outline in plan: 3 to max_outline_points points, in either
// direction, the last joined back to the first, not repeated. It is simple when no two of its
// sides cross or touch, other than neighbours at the point they share, and a side never doubles
// back along the one before it.

inline constexpr std::size_t max_outline_points = 1000; // as doc::Room

// The triangles of a simple outline with an area: indices into it, three per triangle,
// anticlockwise seen from above (+z), whichever way the outline runs. A point in line with its
// neighbours stays a corner of a triangle, so that the triangles' edges meet the outline's sides
// point for point. Throws std::invalid_argument, saying why, if the outline has fewer than 3 or
// more than max_outline_points points, a point that is not finite, no area, or is not simple.
std::vector<std::uint32_t> triangulate_outline(std::span<const glm::dvec2> outline_m);

// The floor of a room with this outline, at height z_m, facing up; UVs are (x, y) in metres.
// Throws std::invalid_argument as triangulate_outline does, or if z_m is not finite.
Mesh room_floor(std::span<const glm::dvec2> outline_m, double z_m);

// The ceiling, at height z_m, facing down; UVs are (x, -y) in metres, so that u x v points down.
// Throws as room_floor does.
Mesh room_ceiling(std::span<const glm::dvec2> outline_m, double z_m);

// The walls of a room with this outline as the room's inside sees them: for each side, a
// rectangle from floor_z_m to ceiling_z_m facing into the room, with no thickness. UVs as face A
// of a wall along the side, running anticlockwise: u from the face's left end, v the height above
// z = 0. A side of a self-intersecting outline faces the side its direction around the whole
// outline puts the inside on. With room_floor and room_ceiling of the same outline and heights,
// a closed mesh whose volume() is minus the outline's area times the room's height.
//
// Throws std::invalid_argument if the outline has fewer than 3 or more than max_outline_points
// points, two neighbouring points are equal, a point or height is not finite, the outline has
// no area (its signed area, by the shoelace formula, is 0), or the ceiling is not above the floor.
//
// leave_out, when not empty, has one flag per side: side i, from outline_m[i] to the next point,
// is left out where leave_out[i] is true, for a side another surface stands on (a wall's face).
// Throws std::invalid_argument too if it is neither empty nor as long as the outline.
Mesh room_walls(std::span<const glm::dvec2> outline_m, double floor_z_m, double ceiling_z_m,
                std::span<const bool> leave_out = {});

} // namespace cs::geom
