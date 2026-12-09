// SPDX-License-Identifier: Apache-2.0

#pragma once

// Walls with thickness, joined where their ends meet, with doorways, passages and windows cut
// through them (ADR 0008's Wall and Opening). Conventions as in mesh.hpp; faces, u and v as in
// wall_face.hpp.

#include <cs/geom/mesh.hpp>

#include <glm/vec2.hpp>

#include <cstddef>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace cs::geom {

// A hole through a wall, from face to face, as doc::Opening.
struct Opening {
    double offset_m = 0.0; // along the wall's centre line, from its start to the near side
    double width_m = 0.0;  // > 0: along the centre line
    double sill_m = 0.0;   // >= 0: from z = 0 to the bottom; 0 for doors and passages
    double height_m = 0.0; // > 0: from the bottom to the top, which is at most the wall's height
};

// The most openings one wall may have: far more than any wall needs, few enough that a hostile
// project cannot make a wall's mesh huge.
inline constexpr std::size_t max_openings_per_wall = 1000;

// The narrowest and lowest an opening may be: a millimetre, far below any door or window, and far
// above the rounding of metre-sized values, so that no face of the wall is a sliver.
inline constexpr double min_opening_m = 1e-3;

// A straight wall standing on z = 0, as doc::Wall.
struct Wall {
    glm::dvec2 start_m{0.0};       // the ends of the centre line, in plan; they must differ
    glm::dvec2 end_m{0.0};         //
    double height_m = 0.0;         // > 0
    double thickness_m = 0.0;      // > 0: centred on the centre line
    std::vector<Opening> openings; // in any order; no two may share a stretch of the length
};

// A wall's surfaces, one mesh for each kind, so that each can have its own material. Together
// they form a closed mesh (whole()) whose normals face out of the wall.
struct WallMesh {
    Mesh face_a;  // the face on the left of the line from start to end, seen from above
    Mesh face_b;  // the face on the right
    Mesh reveals; // the openings' sides, sills (facing up) and heads (facing down)
    Mesh ends;    // the two ends: square at a free end, cut along the joint where walls meet
    Mesh top;     // facing up, at z = height_m
    Mesh bottom;  // facing down, at z = 0
};

// All of a wall's surfaces in one mesh.
Mesh whole(const WallMesh& wall);

// A wall's mesh, or why it cannot be built.
struct BuiltWall {
    std::optional<WallMesh> mesh; // absent when the wall cannot be built
    std::string problem;          // empty when it can; otherwise a sentence for the curator
};

// Builds each wall, joined to the walls that end where it ends: walls are joined at a point
// where an end of each is exactly equal (bit for bit) to an end of the others. Around such a
// point each wall's face meets the facing face of its neighbour, so that the walls fill the
// corner with no gap and no overlap, whatever their angles and thicknesses: two walls are
// mitred, three or more meet like the walls of a T or a star. Neighbours share their joint's
// corners bit for bit. An end that meets no other wall is
// square. A wall that ends against the middle of another is not joined: the two overlap.
//
// The result has one entry for each wall, in order. A wall that cannot be built has a problem
// and no mesh:
// - an end, the height or the thickness is not finite, the ends are equal, the height or the
//   thickness is not positive; such a wall is also left out of its joints, as if it were not
//   there;
// - it runs from a joint in the same direction as another wall, so the two overlap, or at so
//   sharp an angle (below about 2.3 degrees) that their mitre would be a long spike; two walls
//   nearly in line, whose mitre would be such a spike only because their thicknesses differ, both
//   end on one line through the joint instead, square to the mean of their directions;
// - a face would have no length, because the wall is too short for the angles of its joints;
// - it has more than max_openings_per_wall openings;
// - an opening's width or height is less than min_opening_m, its offset or sill not finite or
//   its sill negative; it reaches beyond the wall's ends or into a joint (it must lie where both
//   faces are, and leave some wall between it and each end); its top is above the wall's top (a
//   top or sill within 1e-9 m of the top or the floor, either side, is taken as reaching it); or
//   it overlaps or touches another opening along the wall's length, even if one is above the
//   other (a window over a door is not supported).
// A wall with a problem of the last two kinds still shapes its neighbours' joints.
//
// Each face's UVs are wall_face_frame()'s (u, v), from the face's left end and the height above
// z = 0, so that a face reaching past the centre line's end into a joint has u < 0, or u above
// the wall's length, there; works hung by on_wall_transform() line up with the texture. The other
// surfaces' UVs are in metres from the world's origin.
std::vector<BuiltWall> wall_meshes(std::span<const Wall> walls);

// One wall on its own, with square ends. Throws std::invalid_argument, its message
// "geom::wall_mesh: " and the problem wall_meshes() would give, if it cannot be built.
WallMesh wall_mesh(const Wall& wall);

} // namespace cs::geom
