// SPDX-License-Identifier: Apache-2.0

// The inside of a box room (room.hpp): the skeleton scene's gallery, 6 m along x, 4 m along y and
// 3.5 m high, with its floor, ceiling and four walls facing in, and UVs in metres. Then rooms of
// any outline: floors, ceilings and walls from an outline, convex or not, either way round.

#include "mesh_checks.hpp"

#include <cs/core/random.hpp>
#include <cs/geom/room.hpp>
#include <cs/geom/wall_face.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <glm/geometric.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <numbers>
#include <stdexcept>
#include <string>
#include <vector>

using namespace cs::geom;
using namespace cs::geom::test;
using Catch::Matchers::WithinAbs;
using glm::dvec2;
using glm::dvec3;

namespace {

constexpr double infinity = std::numeric_limits<double>::infinity();
constexpr double not_a_number = std::numeric_limits<double>::quiet_NaN();

// The skeleton's gallery (tests/scenes/skeleton/README.md).
constexpr double width_m = 6.0;  // along x
constexpr double depth_m = 4.0;  // along y
constexpr double height_m = 3.5; // along z

// One of the room's six faces, as room.hpp describes it.
struct RoomFace {
    const char* name;
    dvec3 normal;   // into the room
    double plane_m; // dot(normal, p) for every point p of the face
    double area_m2;
    dvec2 (*uv)(const dvec3& p); // the UV of a point of the face, in metres
};

// The walls' UVs are those of face A of a wall standing outside each side of the outline, which
// runs anticlockwise (0, 0), (6, 0), (6, 4), (0, 4). Face A's u runs from the wall's end, its left
// end seen facing it (wall_face.hpp), and v is the height:
// - side (0, 0) -> (6, 0): seen from inside, facing -y, the left end is (6, 0): u = 6 - x.
// - side (6, 0) -> (6, 4): facing +x, the left end is (6, 4): u = 4 - y.
// - side (6, 4) -> (0, 4): facing +y, the left end is (0, 4): u = x.
// - side (0, 4) -> (0, 0): facing -x, the left end is (0, 0): u = y.
// Areas: floor and ceiling 6 * 4 = 24 m^2; walls along x 6 * 3.5 = 21 m^2, along y 4 * 3.5 =
// 14 m^2. In all 2 * 24 + 2 * 21 + 2 * 14 = 118 m^2.
const std::array<RoomFace, 6> faces{{
    {"floor", {0.0, 0.0, 1.0}, 0.0, 24.0, [](const dvec3& p) { return dvec2(p.x, p.y); }},
    {"ceiling",
     {0.0, 0.0, -1.0},
     -height_m,
     24.0,
     [](const dvec3& p) { return dvec2(p.x, depth_m - p.y); }},
    {"wall on y = 0",
     {0.0, 1.0, 0.0},
     0.0,
     21.0,
     [](const dvec3& p) { return dvec2(width_m - p.x, p.z); }},
    {"wall on x = 6",
     {-1.0, 0.0, 0.0},
     -width_m,
     14.0,
     [](const dvec3& p) { return dvec2(depth_m - p.y, p.z); }},
    {"wall on y = 4",
     {0.0, -1.0, 0.0},
     -depth_m,
     21.0,
     [](const dvec3& p) { return dvec2(p.x, p.z); }},
    {"wall on x = 0", {1.0, 0.0, 0.0}, 0.0, 14.0, [](const dvec3& p) { return dvec2(p.y, p.z); }},
}};

// Which of the six faces a normal belongs to, or -1. The normals are unit vectors along the axes,
// so a cosine within 1e-9 of 1 picks one face and only one.
int face_of(const dvec3& normal) {
    for (std::size_t k = 0; k < faces.size(); ++k) {
        if (glm::dot(normal, faces[k].normal) >= 1.0 - 1e-9) {
            return static_cast<int>(k);
        }
    }
    return -1;
}

Mesh gallery() {
    return room_mesh(width_m, depth_m, height_m);
}

} // namespace

TEST_CASE("room_mesh(6, 4, 3.5): keeps the mesh conventions, with UVs in metres", "[geom][room]") {
    const Mesh room = gallery();
    check_mesh_conventions(room);
    check_uvs_in_metres(room);
}

TEST_CASE("room_mesh(6, 4, 3.5): a floor, a ceiling and four walls, with inward normals",
          "[geom][room]") {
    const Mesh room = gallery();
    check_mesh_conventions(room);

    // Every triangle belongs to one of the six faces, by its normal, and lies in that face's
    // plane; the faces have their full areas.
    std::array<double, 6> area_m2{};
    std::size_t unclassified = 0;
    std::size_t off_plane = 0;
    for (std::size_t t = 0; t < triangle_count(room); ++t) {
        const Triangle tri = triangle(room, t);
        const int k = face_of(tri.n[0]);
        if (k < 0) {
            ++unclassified;
            continue;
        }
        const RoomFace& face = faces[static_cast<std::size_t>(k)];
        area_m2[static_cast<std::size_t>(k)] += triangle_area(tri);
        for (const dvec3& p : tri.p) {
            if (!(std::abs(glm::dot(face.normal, p) - face.plane_m) <= tolerance_m)) {
                ++off_plane;
            }
        }
    }
    CHECK(unclassified == 0);
    CHECK(off_plane == 0);
    for (std::size_t k = 0; k < faces.size(); ++k) {
        INFO(faces[k].name);
        CHECK_THAT(area_m2[k], WithinAbs(faces[k].area_m2, tolerance_m));
    }

    // Every normal points towards the room's centre.
    const dvec3 centre{width_m / 2.0, depth_m / 2.0, height_m / 2.0};
    std::size_t outward = 0;
    for (std::size_t i = 0; i < room.positions.size(); ++i) {
        if (!(glm::dot(room.normals[i], centre - room.positions[i]) > 0.0)) {
            ++outward;
        }
    }
    CHECK(outward == 0);

    // The room runs from (0, 0, 0) to (6, 4, 3.5): width along x, depth along y.
    const Bounds b = bounds(room);
    CHECK_THAT(b.lo, VecWithin(dvec3(0.0, 0.0, 0.0), tolerance_m));
    CHECK_THAT(b.hi, VecWithin(dvec3(width_m, depth_m, height_m), tolerance_m));
}

TEST_CASE("room_mesh(6, 4, 3.5): total area 118 m^2", "[geom][room]") {
    // 2 * 6 * 4 + 2 * 6 * 3.5 + 2 * 4 * 3.5 = 48 + 42 + 28 = 118 m^2, within the issue's 1e-9.
    CHECK_THAT(area(gallery()), WithinAbs(118.0, 1e-9));
}

TEST_CASE("room_mesh(6, 4, 3.5): closed, with volume -84 m^3 because it faces inwards",
          "[geom][room]") {
    // room.hpp: volume() is -width * depth * height = -6 * 4 * 3.5 = -84 m^3. The corners are
    // exact in binary, so 1e-9 m^3 allows only rounding.
    const Mesh room = gallery();
    CHECK(is_closed(room));
    CHECK_THAT(volume(room), WithinAbs(-84.0, 1e-9));
}

TEST_CASE("room_mesh(6, 4, 3.5): UVs are metres on each face", "[geom][room]") {
    // Floor (x, y); ceiling (x, 4 - y); walls as in `faces` above.
    const Mesh room = gallery();
    check_mesh_conventions(room);

    std::size_t wrong = 0;
    std::size_t first_wrong = 0;
    for (std::size_t t = 0; t < triangle_count(room); ++t) {
        const Triangle tri = triangle(room, t);
        const int k = face_of(tri.n[0]);
        REQUIRE(k >= 0);
        const RoomFace& face = faces[static_cast<std::size_t>(k)];
        for (std::size_t c = 0; c < 3; ++c) {
            const dvec2 expected = face.uv(tri.p[c]);
            if (!(glm::length(tri.uv[c] - expected) <= tolerance_m)) {
                if (wrong == 0) {
                    first_wrong = t;
                }
                ++wrong;
            }
        }
    }
    INFO("first triangle with a wrong UV: " << first_wrong);
    CHECK(wrong == 0);
}

TEST_CASE("room_mesh(6, 4, 3.5): the walls are the faces A of walls standing outside the outline",
          "[geom][room]") {
    // As in the skeleton scene: each wall is 0.1 m thick, its centre line 0.05 m outside a side
    // of the outline and running with it, anticlockwise, so that its face A is on the side and
    // faces into the room. The room's wall surfaces are those faces: same plane, same normal, and
    // UVs that are the faces' (u, v).
    struct Side {
        dvec2 from;
        dvec2 to;
        dvec2 outward;
        std::size_t face; // into `faces`
    };
    const std::array<Side, 4> sides{{
        {{0.0, 0.0}, {width_m, 0.0}, {0.0, -1.0}, 2},
        {{width_m, 0.0}, {width_m, depth_m}, {1.0, 0.0}, 3},
        {{width_m, depth_m}, {0.0, depth_m}, {0.0, 1.0}, 4},
        {{0.0, depth_m}, {0.0, 0.0}, {-1.0, 0.0}, 5},
    }};

    const Mesh room = gallery();
    check_mesh_conventions(room);

    for (const Side& side : sides) {
        INFO(faces[side.face].name);
        const FaceFrame frame = wall_face_frame(side.from + side.outward * 0.05,
                                                side.to + side.outward * 0.05, 0.1, WallFace::a);
        CHECK_THAT(frame.normal, VecWithin(faces[side.face].normal, unit_tolerance));

        std::size_t vertices = 0;
        std::size_t off_face = 0;
        std::size_t wrong_uv = 0;
        for (std::size_t t = 0; t < triangle_count(room); ++t) {
            const Triangle tri = triangle(room, t);
            if (face_of(tri.n[0]) != static_cast<int>(side.face)) {
                continue;
            }
            for (std::size_t c = 0; c < 3; ++c) {
                ++vertices;
                const dvec3 d = tri.p[c] - frame.origin;
                const double u = glm::dot(d, frame.u);
                const double v = glm::dot(d, frame.v);
                if (!(std::abs(glm::dot(d, frame.normal)) <= tolerance_m) ||
                    !(u >= -tolerance_m && u <= frame.length_m + tolerance_m)) {
                    ++off_face;
                }
                if (!(glm::length(tri.uv[c] - dvec2(u, v)) <= tolerance_m)) {
                    ++wrong_uv;
                }
            }
        }
        CHECK(vertices > 0);
        CHECK(off_face == 0);
        CHECK(wrong_uv == 0);
    }
}

TEST_CASE("room_mesh: other sizes", "[geom][room]") {
    SECTION("2.5 x 7 x 3 m") {
        // Area 2 * 2.5 * 7 + 2 * 2.5 * 3 + 2 * 7 * 3 = 35 + 15 + 42 = 92 m^2; volume
        // -2.5 * 7 * 3 = -52.5 m^3.
        const Mesh room = room_mesh(2.5, 7.0, 3.0);
        check_mesh_conventions(room);
        check_uvs_in_metres(room);
        CHECK(is_closed(room));
        CHECK_THAT(area(room), WithinAbs(92.0, 1e-9));
        CHECK_THAT(volume(room), WithinAbs(-52.5, 1e-9));
        const Bounds b = bounds(room);
        CHECK_THAT(b.lo, VecWithin(dvec3(0.0, 0.0, 0.0), tolerance_m));
        CHECK_THAT(b.hi, VecWithin(dvec3(2.5, 7.0, 3.0), tolerance_m));
    }
    SECTION("5.3 x 4.7 x 3.1 m, not exact in binary") {
        // Area 2 (5.3 * 4.7 + 5.3 * 3.1 + 4.7 * 3.1) = 2 (24.91 + 16.43 + 14.57) = 111.82 m^2;
        // volume -5.3 * 4.7 * 3.1 = -77.221 m^3. Rounding of the inputs is about 1e-15 relative.
        const Mesh room = room_mesh(5.3, 4.7, 3.1);
        check_mesh_conventions(room);
        check_uvs_in_metres(room);
        CHECK(is_closed(room));
        CHECK_THAT(area(room), WithinAbs(111.82, 1e-9));
        CHECK_THAT(volume(room), WithinAbs(-77.221, 1e-9));
    }
}

TEST_CASE("room_mesh: rejects sizes that are not positive and finite", "[geom][room]") {
    CHECK_THROWS_AS(room_mesh(0.0, 4.0, 3.5), std::invalid_argument);
    CHECK_THROWS_AS(room_mesh(6.0, 0.0, 3.5), std::invalid_argument);
    CHECK_THROWS_AS(room_mesh(6.0, 4.0, 0.0), std::invalid_argument);
    CHECK_THROWS_AS(room_mesh(-6.0, 4.0, 3.5), std::invalid_argument);
    CHECK_THROWS_AS(room_mesh(6.0, -4.0, 3.5), std::invalid_argument);
    CHECK_THROWS_AS(room_mesh(6.0, 4.0, -3.5), std::invalid_argument);
    CHECK_THROWS_AS(room_mesh(not_a_number, 4.0, 3.5), std::invalid_argument);
    CHECK_THROWS_AS(room_mesh(6.0, not_a_number, 3.5), std::invalid_argument);
    CHECK_THROWS_AS(room_mesh(6.0, 4.0, not_a_number), std::invalid_argument);
    CHECK_THROWS_AS(room_mesh(infinity, 4.0, 3.5), std::invalid_argument);
    CHECK_THROWS_AS(room_mesh(6.0, infinity, 3.5), std::invalid_argument);
    CHECK_THROWS_AS(room_mesh(6.0, 4.0, infinity), std::invalid_argument);
}

// ---- Rooms of any outline (room.hpp): floors, ceilings and walls ------------------------------
//
// The L-shaped room of M2-01: (0, 0), (6, 0), (6, 3), (3, 3), (3, 6), (0, 6), anticlockwise.
// Shoelace: 2A = 0 + 18 + 9 + 9 + 18 + 0 = 54, so A = 27 m^2 = 6 x 6 - 3 x 3. Perimeter 24 m.

namespace {

const std::vector<dvec2> l_outline{{0.0, 0.0}, {6.0, 0.0}, {6.0, 3.0},
                                   {3.0, 3.0}, {3.0, 6.0}, {0.0, 6.0}};

// Areas here are sums over a few to a thousand triangles of products of metre-sized doubles, each
// exact to about 1e-15 relative; 1e-9 m^2 is the owner's tolerance for the floor and still catches
// any missing or doubled triangle, which is at least a square millimetre.
constexpr double outline_area_tolerance = 1e-9;

std::vector<dvec2> reversed(std::vector<dvec2> outline) {
    std::reverse(outline.begin(), outline.end());
    return outline;
}

// Twice the signed area of a triangle in plan: positive when anticlockwise seen from above.
double cross2(dvec2 a, dvec2 b, dvec2 c) {
    return (b.x - a.x) * (c.y - a.y) - (b.y - a.y) * (c.x - a.x);
}

// The shoelace formula: positive for an anticlockwise outline.
double signed_area(const std::vector<dvec2>& outline) {
    double twice = 0.0;
    for (std::size_t i = 0; i < outline.size(); ++i) {
        const dvec2 a = outline[i];
        const dvec2 b = outline[(i + 1) % outline.size()];
        twice += a.x * b.y - b.x * a.y;
    }
    return twice / 2.0;
}

double perimeter(const std::vector<dvec2>& outline) {
    double sum = 0.0;
    for (std::size_t i = 0; i < outline.size(); ++i) {
        sum += glm::length(outline[(i + 1) % outline.size()] - outline[i]);
    }
    return sum;
}

// A star of n points (n even) around (cx, cy), alternately r1 and r2 from its centre: simple, and
// every side seen from the centre, so its area is n triangles from the centre between neighbours,
// each r1 r2 sin(2 pi / n) / 2.
std::vector<dvec2> star(std::size_t n, double r1, double r2) {
    std::vector<dvec2> outline;
    for (std::size_t i = 0; i < n; ++i) {
        const double a = 2.0 * std::numbers::pi * static_cast<double>(i) / static_cast<double>(n);
        const double r = i % 2 == 0 ? r1 : r2;
        outline.emplace_back(1.0 + r * std::cos(a), 2.0 + r * std::sin(a));
    }
    return outline;
}

double star_area(std::size_t n, double r1, double r2) {
    return static_cast<double>(n) * 0.5 * r1 * r2 *
           std::sin(2.0 * std::numbers::pi / static_cast<double>(n));
}

// A comb: a base 5 x 1 with three teeth 1 x 2 on it. Area 5 + 3 x 2 = 11 m^2; non-convex, with
// four reflex corners.
const std::vector<dvec2> comb_outline{{0.0, 0.0}, {5.0, 0.0}, {5.0, 3.0}, {4.0, 3.0},
                                      {4.0, 1.0}, {3.0, 1.0}, {3.0, 3.0}, {2.0, 3.0},
                                      {2.0, 1.0}, {1.0, 1.0}, {1.0, 3.0}, {0.0, 3.0}};

// The L-shaped outline with a point in line with its neighbours, (3, 0) between (0, 0) and (6, 0).
const std::vector<dvec2> l_outline_in_line{{0.0, 0.0}, {3.0, 0.0}, {6.0, 0.0}, {6.0, 3.0},
                                           {3.0, 3.0}, {3.0, 6.0}, {0.0, 6.0}};

// A triangle 4 x 3: area 6 m^2.
const std::vector<dvec2> triangle_outline{{0.0, 0.0}, {4.0, 0.0}, {0.0, 3.0}};

// A bow tie: the side from (0, 0) to (4, 4) crosses the side from (4, 0) to (0, 2) at
// (4/3, 4/3). Shoelace: 2A = 0 - 16 + 8 + 0 = -8, so its signed area is -4: overall clockwise.
const std::vector<dvec2> bow_tie{{0.0, 0.0}, {4.0, 4.0}, {4.0, 0.0}, {0.0, 2.0}};

struct NamedOutline {
    const char* name;
    std::vector<dvec2> outline;
};

std::vector<NamedOutline> simple_outlines() {
    return {
        {"the L-shaped room", l_outline},
        {"the L-shaped room, clockwise", reversed(l_outline)},
        {"the L-shaped room with a point in line with its neighbours", l_outline_in_line},
        {"the same, clockwise", reversed(l_outline_in_line)},
        {"a triangle", triangle_outline},
        {"a clockwise triangle", reversed(triangle_outline)},
        {"a comb", comb_outline},
        {"a clockwise comb", reversed(comb_outline)},
        {"a star of max_outline_points points", star(max_outline_points, 10.0, 9.0)},
    };
}

// Outlines that are not simple, or have no area, and so have no floor.
std::vector<NamedOutline> outlines_without_floor() {
    return {
        {"no points", {}},
        {"one point", {{0.0, 0.0}}},
        {"two points", {{0.0, 0.0}, {4.0, 0.0}}},
        {"three points in a line: no area", {{0.0, 0.0}, {1.0, 0.0}, {2.0, 0.0}}},
        {"a bow tie: two sides cross", bow_tie},
        // (2, 2) is a corner twice: two sides that are not neighbours touch there.
        {"two corners at the same point",
         {{0.0, 0.0}, {4.0, 0.0}, {2.0, 2.0}, {4.0, 4.0}, {0.0, 4.0}, {2.0, 2.0}}},
        // The corner (2, 0) lies on the side from (0, 0) to (4, 0), which is not a neighbour of
        // the sides that meet there.
        {"a corner on another side", {{0.0, 0.0}, {4.0, 0.0}, {4.0, 4.0}, {2.0, 0.0}, {0.0, 4.0}}},
        // The side from (0, 6) back to (0, 0) runs back along the one from (0, 4) to (0, 6).
        {"a side doubling back along the one before it",
         {{0.0, 0.0}, {4.0, 0.0}, {0.0, 4.0}, {0.0, 6.0}}},
        // A side of no length: the sides before and after it, not neighbours, touch at the point.
        {"a point repeated", {{0.0, 0.0}, {4.0, 0.0}, {4.0, 0.0}, {4.0, 3.0}, {0.0, 3.0}}},
        {"the first point repeated at the end",
         {{0.0, 0.0}, {4.0, 0.0}, {4.0, 3.0}, {0.0, 3.0}, {0.0, 0.0}}},
        {"a NaN point", {{0.0, 0.0}, {4.0, 0.0}, {not_a_number, 3.0}, {0.0, 3.0}}},
        {"an infinite point", {{0.0, 0.0}, {4.0, 0.0}, {4.0, infinity}, {0.0, 3.0}}},
        {"more than max_outline_points points", star(max_outline_points + 2, 10.0, 9.0)},
    };
}

// Whether a mesh has a vertex at the point q of plan, at any height.
bool has_corner(const Mesh& mesh, dvec2 q) {
    for (const dvec3& p : mesh.positions) {
        if (glm::length(dvec2(p) - q) <= tolerance_m) {
            return true;
        }
    }
    return false;
}

// Checks a floor or ceiling: the conventions, UVs in metres, every vertex at height z with
// normal n and UV (x, y_sign * y), the outline's area, and its corners the outline's points.
void check_flat(const Mesh& mesh, const std::vector<dvec2>& outline, double z, dvec3 n,
                double y_sign) {
    check_mesh_conventions(mesh);
    check_uvs_in_metres(mesh);
    CHECK_THAT(area(mesh), WithinAbs(std::abs(signed_area(outline)), outline_area_tolerance));

    std::size_t wrong_z = 0;
    std::size_t wrong_normal = 0;
    std::size_t wrong_uv = 0;
    std::size_t not_outline = 0;
    for (std::size_t i = 0; i < mesh.positions.size(); ++i) {
        const dvec3& p = mesh.positions[i];
        if (!(std::abs(p.z - z) <= tolerance_m)) {
            ++wrong_z;
        }
        if (!(glm::length(mesh.normals[i] - n) <= unit_tolerance)) {
            ++wrong_normal;
        }
        if (!(glm::length(mesh.uvs[i] - dvec2(p.x, y_sign * p.y)) <= tolerance_m)) {
            ++wrong_uv;
        }
        // The triangles' corners are the outline's points (indices into it): no new points.
        bool found = false;
        for (const dvec2& q : outline) {
            if (glm::length(dvec2(p) - q) <= tolerance_m) {
                found = true;
                break;
            }
        }
        if (!found) {
            ++not_outline;
        }
    }
    CHECK(wrong_z == 0);
    CHECK(wrong_normal == 0);
    CHECK(wrong_uv == 0);
    CHECK(not_outline == 0);

    // Every point of the outline is a corner, even one in line with its neighbours.
    std::size_t unused = 0;
    for (const dvec2& q : outline) {
        if (!has_corner(mesh, q)) {
            ++unused;
        }
    }
    CHECK(unused == 0);
}

// Checks the walls of a room: the conventions, UVs in metres, and for each side of the outline a
// rectangle from floor_z to ceiling_z, side length x height, in the side's vertical plane, facing
// the inside (left of each side for an outline whose signed area is positive, right otherwise),
// with the UVs of face A of a zero-thickness wall along the side running anticlockwise.
void check_room_walls(const Mesh& mesh, const std::vector<dvec2>& outline, double floor_z,
                      double ceiling_z) {
    check_mesh_conventions(mesh);
    check_uvs_in_metres(mesh);
    const double h = ceiling_z - floor_z;
    CHECK_THAT(area(mesh), WithinAbs(perimeter(outline) * h, outline_area_tolerance));

    const bool anticlockwise = signed_area(outline) > 0.0;
    std::vector<double> side_area(outline.size(), 0.0);
    std::size_t on_no_side = 0;
    std::size_t wrong_normal = 0;
    std::size_t wrong_uv = 0;
    for (std::size_t t = 0; t < triangle_count(mesh); ++t) {
        const Triangle tri = triangle(mesh, t);
        bool found = false;
        for (std::size_t k = 0; k < outline.size() && !found; ++k) {
            const dvec2 a = outline[k];
            const dvec2 b = outline[(k + 1) % outline.size()];
            const double len = glm::length(b - a);
            const dvec2 along = (b - a) / len;
            const dvec2 left{-along.y, along.x};
            bool on_side = true;
            for (const dvec3& p : tri.p) {
                const dvec2 d = dvec2(p) - a;
                const double s = glm::dot(d, along);
                on_side = on_side && std::abs(glm::dot(d, left)) <= tolerance_m &&
                          s >= -tolerance_m && s <= len + tolerance_m &&
                          p.z >= floor_z - tolerance_m && p.z <= ceiling_z + tolerance_m;
            }
            if (!on_side) {
                continue;
            }
            found = true;
            side_area[k] += triangle_area(tri);
            const FaceFrame frame = anticlockwise ? wall_face_frame(a, b, 0.0, WallFace::a)
                                                  : wall_face_frame(b, a, 0.0, WallFace::a);
            const dvec3 inside = anticlockwise ? dvec3(left, 0.0) : dvec3(-left, 0.0);
            for (std::size_t c = 0; c < 3; ++c) {
                if (!(glm::length(tri.n[c] - inside) <= unit_tolerance)) {
                    ++wrong_normal;
                }
                const dvec2 uv{glm::dot(tri.p[c] - frame.origin, frame.u), tri.p[c].z};
                if (!(glm::length(tri.uv[c] - uv) <= tolerance_m)) {
                    ++wrong_uv;
                }
            }
        }
        if (!found) {
            ++on_no_side;
        }
    }
    CHECK(on_no_side == 0);
    CHECK(wrong_normal == 0);
    CHECK(wrong_uv == 0);
    std::size_t wrong_area = 0;
    for (std::size_t k = 0; k < outline.size(); ++k) {
        const double len = glm::length(outline[(k + 1) % outline.size()] - outline[k]);
        if (!(std::abs(side_area[k] - len * h) <= outline_area_tolerance)) {
            ++wrong_area;
        }
    }
    CHECK(wrong_area == 0);
}

} // namespace

TEST_CASE("room_floor, criterion: the L-shaped room's floor has the outline's area, 27 m^2, and "
          "faces up",
          "[geom][room][accuracy]") {
    const Mesh floor = room_floor(l_outline, 0.0);
    // Normal (0, 0, 1), z = 0, UV (x, y); area 27 m^2 within the owner's 1e-9 m^2.
    check_flat(floor, l_outline, 0.0, {0.0, 0.0, 1.0}, 1.0);
    CHECK_THAT(area(floor), WithinAbs(27.0, 1e-9));
}

TEST_CASE("room_ceiling, criterion: the L-shaped room's ceiling faces down, with UVs (x, -y)",
          "[geom][room][accuracy]") {
    const Mesh ceiling = room_ceiling(l_outline, 3.0);
    check_flat(ceiling, l_outline, 3.0, {0.0, 0.0, -1.0}, -1.0);
    CHECK_THAT(area(ceiling), WithinAbs(27.0, 1e-9));
}

TEST_CASE("room_floor and room_ceiling: any simple outline, convex or not, either way round",
          "[geom][room][accuracy]") {
    for (const NamedOutline& o : simple_outlines()) {
        INFO(o.name);
        {
            INFO("floor at z = 0.25");
            check_flat(room_floor(o.outline, 0.25), o.outline, 0.25, {0.0, 0.0, 1.0}, 1.0);
        }
        {
            INFO("ceiling at z = 3.25");
            check_flat(room_ceiling(o.outline, 3.25), o.outline, 3.25, {0.0, 0.0, -1.0}, -1.0);
        }
    }
}

TEST_CASE("room_floor: the analytic areas of the outlines", "[geom][room][accuracy]") {
    // Written out, not from the shoelace helper: L 27, triangle 4 x 3 / 2 = 6, comb 11 m^2.
    CHECK_THAT(area(room_floor(reversed(l_outline), 0.0)), WithinAbs(27.0, 1e-9));
    CHECK_THAT(area(room_floor(l_outline_in_line, 0.0)), WithinAbs(27.0, 1e-9));
    CHECK_THAT(area(room_floor(triangle_outline, 0.0)), WithinAbs(6.0, 1e-9));
    CHECK_THAT(area(room_floor(comb_outline, 0.0)), WithinAbs(11.0, 1e-9));
    // The star: 1000 x 0.5 x 10 x 9 x sin(2 pi / 1000) = 282.74 m^2. The points are rounded to
    // about 1e-15 m, so the area is exact to about 1e-12 m^2.
    CHECK_THAT(area(room_floor(star(max_outline_points, 10.0, 9.0), 0.0)),
               WithinAbs(star_area(max_outline_points, 10.0, 9.0), 1e-9));
}

TEST_CASE("room_floor: a point in line with its neighbours stays a corner", "[geom][room]") {
    // (3, 0) lies between (0, 0) and (6, 0); the floor's edges must meet the walls' sides point
    // for point, so it is a corner of a triangle.
    const Mesh floor = room_floor(l_outline_in_line, 0.0);
    CHECK(has_corner(floor, {3.0, 0.0}));
}

TEST_CASE("triangulate_outline: n - 2 anticlockwise triangles over the outline's points",
          "[geom][room]") {
    for (const NamedOutline& o : simple_outlines()) {
        INFO(o.name);
        const std::vector<std::uint32_t> indices = triangulate_outline(o.outline);
        const std::size_t n = o.outline.size();
        // A triangulation of a simple polygon by its own n points has n - 2 triangles.
        REQUIRE(indices.size() == 3 * (n - 2));
        std::vector<bool> used(n, false);
        std::size_t out_of_range = 0;
        std::size_t not_anticlockwise = 0;
        double sum = 0.0;
        for (std::size_t t = 0; t < indices.size() / 3; ++t) {
            bool in_range = true;
            for (std::size_t c = 0; c < 3; ++c) {
                if (indices[3 * t + c] >= n) {
                    in_range = false;
                } else {
                    used[indices[3 * t + c]] = true;
                }
            }
            if (!in_range) {
                ++out_of_range;
                continue;
            }
            const double twice = cross2(o.outline[indices[3 * t]], o.outline[indices[3 * t + 1]],
                                        o.outline[indices[3 * t + 2]]);
            if (!(twice > 0.0)) {
                ++not_anticlockwise;
            }
            sum += twice / 2.0;
        }
        CHECK(out_of_range == 0);
        CHECK(not_anticlockwise == 0);
        CHECK(std::count(used.begin(), used.end(), false) == 0);
        // The triangles, all anticlockwise, add up to the outline's area: none overlap.
        CHECK_THAT(sum, WithinAbs(std::abs(signed_area(o.outline)), outline_area_tolerance));
    }
}

TEST_CASE("room_floor, criterion: a self-intersecting outline is rejected with a message",
          "[geom][room]") {
    CHECK_THROWS_AS(triangulate_outline(bow_tie), std::invalid_argument);
    CHECK_THROWS_AS(room_floor(bow_tie, 0.0), std::invalid_argument);
    CHECK_THROWS_AS(room_ceiling(bow_tie, 3.0), std::invalid_argument);
    std::string message;
    try {
        (void)room_floor(bow_tie, 0.0);
    } catch (const std::invalid_argument& e) {
        message = e.what();
    }
    CHECK_FALSE(message.empty());
}

TEST_CASE("triangulate_outline, room_floor and room_ceiling: reject outlines that are not simple "
          "or have no area",
          "[geom][room]") {
    for (const NamedOutline& o : outlines_without_floor()) {
        INFO(o.name);
        CHECK_THROWS_AS(triangulate_outline(o.outline), std::invalid_argument);
        CHECK_THROWS_AS(room_floor(o.outline, 0.0), std::invalid_argument);
        CHECK_THROWS_AS(room_ceiling(o.outline, 3.0), std::invalid_argument);
    }
}

TEST_CASE("room_floor and room_ceiling: reject a height that is not finite", "[geom][room]") {
    CHECK_THROWS_AS(room_floor(l_outline, not_a_number), std::invalid_argument);
    CHECK_THROWS_AS(room_floor(l_outline, infinity), std::invalid_argument);
    CHECK_THROWS_AS(room_floor(l_outline, -infinity), std::invalid_argument);
    CHECK_THROWS_AS(room_ceiling(l_outline, not_a_number), std::invalid_argument);
    CHECK_THROWS_AS(room_ceiling(l_outline, infinity), std::invalid_argument);
}

TEST_CASE("room_walls: the walls face into the room, with the UVs of face A running "
          "anticlockwise",
          "[geom][room][accuracy]") {
    SECTION("every simple outline") {
        for (const NamedOutline& o : simple_outlines()) {
            INFO(o.name);
            check_room_walls(room_walls(o.outline, 0.0, 3.0), o.outline, 0.0, 3.0);
        }
    }
    SECTION("the L-shaped room: 24 m of wall 3 m high, 72 m^2") {
        CHECK_THAT(area(room_walls(l_outline, 0.0, 3.0)), WithinAbs(72.0, 1e-9));
    }
    SECTION("between heights other than 0") {
        // 24 x (3.7 - 0.5) = 76.8 m^2.
        const Mesh walls = room_walls(l_outline, 0.5, 3.7);
        check_room_walls(walls, l_outline, 0.5, 3.7);
        CHECK_THAT(area(walls), WithinAbs(76.8, 1e-9));
    }
}

TEST_CASE("room_walls: accepts a self-intersecting outline, each side facing the inside of the "
          "outline's direction",
          "[geom][room]") {
    // The bow tie runs clockwise overall (signed area -4), so every side faces its right.
    // Perimeter 4 sqrt(2) + 4 + sqrt(20) + 2; area that x 3.
    REQUIRE(signed_area(bow_tie) < 0.0);
    const Mesh walls = room_walls(bow_tie, 0.0, 3.0);
    check_room_walls(walls, bow_tie, 0.0, 3.0);
    CHECK_THAT(area(walls),
               WithinAbs((4.0 * std::sqrt(2.0) + 4.0 + std::sqrt(20.0) + 2.0) * 3.0, 1e-9));
}

TEST_CASE("rooms: floor, ceiling and walls of one outline together are closed, with volume "
          "minus the area times the height",
          "[geom][room][accuracy]") {
    // The floor's triangles meet the walls' sides point for point, so the three meshes appended
    // are closed; they face into the room, so the volume is negative: -A (ceiling - floor).
    // Tolerance as for the areas: 1e-9 m^3, sums of products of metre-sized doubles.
    SECTION("every simple outline") {
        for (const NamedOutline& o : simple_outlines()) {
            INFO(o.name);
            for (const auto& [floor_z, ceiling_z] :
                 std::array<std::array<double, 2>, 2>{{{0.0, 3.0}, {0.5, 3.7}}}) {
                INFO("from " << floor_z << " to " << ceiling_z);
                Mesh room = room_floor(o.outline, floor_z);
                append(room, room_ceiling(o.outline, ceiling_z));
                append(room, room_walls(o.outline, floor_z, ceiling_z));
                check_mesh_conventions(room);
                CHECK(is_closed(room));
                CHECK_THAT(
                    volume(room),
                    WithinAbs(-std::abs(signed_area(o.outline)) * (ceiling_z - floor_z), 1e-9));
            }
        }
    }
    SECTION("the L-shaped room, 3 m high: -81 m^3") {
        Mesh room = room_floor(l_outline, 0.0);
        append(room, room_ceiling(l_outline, 3.0));
        append(room, room_walls(l_outline, 0.0, 3.0));
        CHECK(is_closed(room));
        CHECK_THAT(volume(room), WithinAbs(-81.0, 1e-9));
    }
}

TEST_CASE("room_walls: leaves out the sides it is told to, in the outline's own order",
          "[geom][room][accuracy]") {
    // The L-shaped room's sides are 6, 3, 3, 3, 3 and 6 m long, 3 m high: 72 m^2 in all.
    SECTION("its first side, 6 m, and its fourth, 3 m: 72 - 27 = 45 m^2") {
        const std::array<bool, 6> leave_out{true, false, false, true, false, false};
        const Mesh walls = room_walls(l_outline, 0.0, 3.0, leave_out);
        CHECK_THAT(area(walls), WithinAbs(45.0, 1e-9));
        // No quad lies along a side left out: none has both its x at 3 between y = 3 and 6, or
        // its y at 0.
        for (const dvec3& p : walls.positions) {
            CHECK_FALSE((p.y == 0.0 && p.x > 0.0 && p.x < 6.0));
        }
    }
    SECTION("run clockwise, side i is still from point i to the next: (0, 6) to (3, 6), 3 m") {
        std::vector<dvec2> clockwise(l_outline.rbegin(), l_outline.rend());
        const std::array<bool, 6> leave_out{true, false, false, false, false, false};
        CHECK_THAT(area(room_walls(clockwise, 0.0, 3.0, leave_out)), WithinAbs(63.0, 1e-9));
    }
    SECTION("every side: no wall at all") {
        const std::array<bool, 6> leave_out{true, true, true, true, true, true};
        const Mesh walls = room_walls(l_outline, 0.0, 3.0, leave_out);
        CHECK(walls.positions.empty());
        CHECK(walls.indices.empty());
    }
    SECTION("no side, or an empty list: the whole room") {
        const std::array<bool, 6> none{};
        CHECK(room_walls(l_outline, 0.0, 3.0, none) == room_walls(l_outline, 0.0, 3.0));
    }
    SECTION("a list of another length is refused") {
        const std::array<bool, 5> too_short{};
        CHECK_THROWS_AS(room_walls(l_outline, 0.0, 3.0, too_short), std::invalid_argument);
    }
}

TEST_CASE("room_walls: rejects outlines and heights it cannot build", "[geom][room]") {
    const std::vector<NamedOutline> bad{
        {"no points", {}},
        {"two points", {{0.0, 0.0}, {4.0, 0.0}}},
        {"three points in a line: no area", {{0.0, 0.0}, {1.0, 0.0}, {2.0, 0.0}}},
        {"two neighbouring points equal", {{0.0, 0.0}, {4.0, 0.0}, {4.0, 0.0}, {0.0, 3.0}}},
        {"the first point repeated at the end",
         {{0.0, 0.0}, {4.0, 0.0}, {4.0, 3.0}, {0.0, 3.0}, {0.0, 0.0}}},
        {"a NaN point", {{0.0, 0.0}, {4.0, 0.0}, {not_a_number, 3.0}, {0.0, 3.0}}},
        {"an infinite point", {{0.0, 0.0}, {4.0, 0.0}, {4.0, infinity}, {0.0, 3.0}}},
        {"a symmetric bow tie: signed area 0", {{0.0, 0.0}, {2.0, 2.0}, {2.0, 0.0}, {0.0, 2.0}}},
        {"more than max_outline_points points", star(max_outline_points + 2, 10.0, 9.0)},
    };
    for (const NamedOutline& o : bad) {
        INFO(o.name);
        CHECK_THROWS_AS(room_walls(o.outline, 0.0, 3.0), std::invalid_argument);
    }
    CHECK_THROWS_AS(room_walls(l_outline, 3.0, 3.0), std::invalid_argument);
    CHECK_THROWS_AS(room_walls(l_outline, 3.0, 0.0), std::invalid_argument);
    CHECK_THROWS_AS(room_walls(l_outline, not_a_number, 3.0), std::invalid_argument);
    CHECK_THROWS_AS(room_walls(l_outline, 0.0, not_a_number), std::invalid_argument);
    CHECK_THROWS_AS(room_walls(l_outline, -infinity, 3.0), std::invalid_argument);
    CHECK_THROWS_AS(room_walls(l_outline, 0.0, infinity), std::invalid_argument);
}

namespace {

// Twice the outline's signed area, from its first point.
double outline_twice_area(const std::vector<dvec2>& outline) {
    double sum = 0.0;
    for (std::size_t i = 0; i < outline.size(); ++i) {
        const dvec2 p = outline[i] - outline[0];
        const dvec2 q = outline[(i + 1) % outline.size()] - outline[0];
        sum += p.x * q.y - p.y * q.x;
    }
    return sum;
}

// A room a curator might draw: a staircase of 1 to 6 steps (an L at one), turned by a random
// angle and sometimes moved up to a kilometre from the origin, with up to three points along each
// side, computed in doubles so that rounding puts them a little off the side. With
// `nudge_ulps`, some sides also get a point moved up to that many ulps off it on purpose.
std::vector<dvec2> random_room(cs::Rng& rng, int nudge_ulps) {
    const auto u = [&] { return rng.next_double(); };
    const double far = u() < 0.5 ? 0.0 : 1000.0 * u();
    const double angle = 2.0 * std::numbers::pi * u();
    const dvec2 x_axis{std::cos(angle), std::sin(angle)};
    const dvec2 y_axis{-x_axis.y, x_axis.x};
    const auto place = [&](dvec2 p) { return dvec2(far, 0.7 * far) + x_axis * p.x + y_axis * p.y; };

    std::vector<dvec2> corners{{0.0, 0.0}};
    dvec2 step{0.0, 0.0};
    const int steps = 1 + static_cast<int>(u() * 6.0);
    for (int i = 0; i < steps; ++i) {
        step.x += 1.0 + 5.0 * u();
        corners.push_back(step);
        step.y += 1.0 + 5.0 * u();
        corners.push_back(step);
    }
    corners.emplace_back(0.0, step.y);

    std::vector<dvec2> outline;
    for (std::size_t i = 0; i < corners.size(); ++i) {
        const dvec2 a = place(corners[i]);
        const dvec2 b = place(corners[(i + 1) % corners.size()]);
        outline.push_back(a);
        std::vector<double> along;
        for (int k = static_cast<int>(u() * 4.0); k > 0; --k) {
            along.push_back(0.05 + 0.9 * u());
        }
        std::ranges::sort(along);
        for (const double t : along) {
            dvec2 p = a + (b - a) * t;
            if (nudge_ulps > 0 && u() < 0.5) {
                const int ulps = static_cast<int>(u() * (2 * nudge_ulps + 1)) - nudge_ulps;
                for (int j = 0; j < std::abs(ulps); ++j) {
                    p.x = std::nextafter(p.x, ulps > 0 ? infinity : -infinity);
                }
            }
            outline.push_back(p);
        }
    }
    return outline;
}

} // namespace

TEST_CASE("rooms of any outline: points in line with a side, to rounding, divide cleanly",
          "[geom][room][accuracy]") {
    // Random rooms (seeded: cs::hash_seed and cs::Rng), turned, far from the origin, with points
    // along their sides that rounding or a few ulps put a hair off them. Before such points were
    // set aside, about one room in 2000 was refused as not simple or too degenerate. Each must
    // divide into n - 2 triangles facing up, none degenerate, with UVs in metres, whose areas sum
    // to the outline's; with its ceiling and walls it must be closed. The area tolerance is
    // relative: rooms up to ~40 m across a kilometre out sum ~50 products of ~1e3 m values,
    // rounding ~1e-12 of the area, and 1e-9 is the criterion's.
    for (std::uint32_t id = 0; id < 4000; ++id) {
        cs::Rng rng(cs::hash_seed(56, id, 0, 0, 0));
        const std::vector<dvec2> outline = random_room(rng, id % 2 == 0 ? 0 : 3);
        INFO("room " << id << " of " << outline.size() << " points");
        std::vector<std::uint32_t> triangles;
        REQUIRE_NOTHROW(triangles = triangulate_outline(outline));
        REQUIRE(triangles.size() == 3 * (outline.size() - 2));

        const Mesh floor = room_floor(outline, 0.0);
        std::size_t degenerate = 0;
        std::size_t facing_down = 0;
        for (std::size_t t = 0; t < triangle_count(floor); ++t) {
            const dvec3 wn = winding_normal(triangle(floor, t));
            degenerate += wn == dvec3(0.0) ? 1 : 0;
            facing_down += wn.z > 0.0 ? 0 : 1;
        }
        CHECK(degenerate == 0);
        CHECK(facing_down == 0);
        check_uvs_in_metres(floor);
        const double expected = std::abs(outline_twice_area(outline)) / 2.0;
        CHECK_THAT(area(floor), WithinAbs(expected, 1e-9 * expected));

        Mesh room = floor;
        append(room, room_ceiling(outline, 3.0));
        append(room, room_walls(outline, 0.0, 3.0));
        CHECK(is_closed(room));
    }
}

TEST_CASE("rooms of any outline: two sides on one line, far apart, do not meet", "[geom][room]") {
    // Found by the random rooms: four sides along one turned side of a room, where rounding gave
    // the turns between sides 1 and 3 opposite signs, so the outline was refused as crossing
    // itself. The sides are far apart along the line.
    const std::vector<dvec2> outline{{0.0, 0.0},
                                     {0.26656606638541003, -0.22958865128255185},
                                     {1.0186270502118984, -0.87732551179242702},
                                     {1.0305350003635159, -0.88758161922545986},
                                     {1.3574552663374928, -1.1691522780856103},
                                     {2.4389405210784001, 0.086516364940282475}};
    std::vector<std::uint32_t> triangles;
    REQUIRE_NOTHROW(triangles = triangulate_outline(outline));
    CHECK(triangles.size() == 3 * (outline.size() - 2));
}
