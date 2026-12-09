// SPDX-License-Identifier: Apache-2.0

// Walls with thickness, joined at corners, with openings cut through them (walls.hpp, ADR 0008's
// Wall and Opening): face areas with and without openings, the reveals, closed meshes, mitred
// corners with no gap and no overlap at any angle, the walls of an L-shaped room, T and cross
// junctions, and the walls that are rejected, each with a message.

#include "mesh_checks.hpp"

#include <cs/geom/wall_face.hpp>
#include <cs/geom/walls.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <glm/geometric.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <exception>
#include <limits>
#include <numbers>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

using namespace cs::geom;
using namespace cs::geom::test;
using Catch::Matchers::WithinAbs;
using glm::dvec2;
using glm::dvec3;

namespace {

constexpr double infinity = std::numeric_limits<double>::infinity();
constexpr double not_a_number = std::numeric_limits<double>::quiet_NaN();
constexpr double pi = std::numbers::pi;

// Areas and volumes here are sums over a few dozen triangles of products of metre-sized doubles:
// each term is exact to about 1e-15, the sum to about 1e-14. 1e-9 (m^2 or m^3) is the issue's
// tolerance for the mitred corner, and still catches every real mistake, which is at least a
// square millimetre times a metre.
constexpr double measure_tolerance = 1e-9;

// The wall of the first acceptance criterion: 4 m long along x, 3 m high, 0.1 m thick. Face A is
// on its left seen from above, the +y side; face B on the -y side.
constexpr double length_m = 4.0;
constexpr double height_m = 3.0;
constexpr double thickness_m = 0.1;

Wall wall_from(dvec2 start, dvec2 end, double height = height_m, double thickness = thickness_m,
               std::vector<Opening> openings = {}) {
    Wall w;
    w.start_m = start;
    w.end_m = end;
    w.height_m = height;
    w.thickness_m = thickness;
    w.openings = std::move(openings);
    return w;
}

Wall straight_wall(std::vector<Opening> openings = {}) {
    return wall_from({0.0, 0.0}, {length_m, 0.0}, height_m, thickness_m, std::move(openings));
}

// The door of the first criterion: 1 m wide, 2.1 m high, from the floor, 1.5 m from the start.
constexpr Opening door{.offset_m = 1.5, .width_m = 1.0, .sill_m = 0.0, .height_m = 2.1};

// A window: 1 m wide, 1.2 m high, from 0.9 m to 2.1 m, 1.5 m from the start.
constexpr Opening window{.offset_m = 1.5, .width_m = 1.0, .sill_m = 0.9, .height_m = 1.2};

// The left of a direction in plan, seen from above: turned a quarter anticlockwise.
dvec2 left_of(dvec2 d) {
    return {-d.y, d.x};
}

dvec2 direction(dvec2 from, dvec2 to) {
    return glm::normalize(to - from);
}

// The two corners of the joint, in plan, where a wall arriving at `corner` along d_in meets one
// leaving it along d_out, both `thickness` thick (d_in and d_out unit). The faces lie thickness/2
// either side of the centre lines; the left faces' lines meet at corner + m, the right faces' at
// corner - m, where m satisfies dot(m, l_in) = dot(m, l_out) = thickness / 2 for the left normals
// l_in and l_out. By symmetry m = k (l_in + l_out), and then k (1 + dot(l_in, l_out)) =
// thickness / 2. (For two walls at an angle theta between their rays from the corner this is the
// familiar mitre: |m| = (thickness / 2) / sin(theta / 2), along the bisector.)
std::array<dvec2, 2> joint_corners(dvec2 corner, dvec2 d_in, dvec2 d_out, double thickness) {
    const dvec2 l_in = left_of(d_in);
    const dvec2 l_out = left_of(d_out);
    const dvec2 m = (l_in + l_out) * (thickness / 2.0) / (1.0 + glm::dot(l_in, l_out));
    return {corner + m, corner - m};
}

// Whether the mesh has a vertex within `tolerance` of p.
bool has_point(const Mesh& mesh, dvec3 p, double tolerance = tolerance_m) {
    for (const dvec3& q : mesh.positions) {
        if (glm::length(q - p) <= tolerance) {
            return true;
        }
    }
    return false;
}

// The total area of the triangles that face along n (a unit vector): the module's faces are flat,
// so a cosine within 1e-9 of 1 picks those and no others (the faces here differ by at least
// 22.5 degrees).
double area_facing(const Mesh& mesh, dvec3 n) {
    double sum = 0.0;
    for (std::size_t t = 0; t < triangle_count(mesh); ++t) {
        const Triangle tri = triangle(mesh, t);
        if (glm::dot(winding_normal(tri), n) >= 1.0 - 1e-9) {
            sum += triangle_area(tri);
        }
    }
    return sum;
}

// One face of a wall against wall_face_frame(): every vertex lies in the face's plane, has the
// frame's normal, and has the frame's (u, v) as its UV, u measured from the frame's origin (which
// may be negative, or beyond the centre line's length, where the face reaches into a joint).
void check_face(const Mesh& face, const Wall& w, WallFace which) {
    INFO((which == WallFace::a ? "face A" : "face B"));
    check_mesh_conventions(face);
    check_uvs_in_metres(face);
    const FaceFrame frame = wall_face_frame(w.start_m, w.end_m, w.thickness_m, which);
    std::size_t off_plane = 0;
    std::size_t wrong_normal = 0;
    std::size_t wrong_uv = 0;
    for (std::size_t i = 0; i < face.positions.size(); ++i) {
        const dvec3 d = face.positions[i] - frame.origin;
        if (!(std::abs(glm::dot(d, frame.normal)) <= tolerance_m)) {
            ++off_plane;
        }
        if (!(glm::length(face.normals[i] - frame.normal) <= unit_tolerance)) {
            ++wrong_normal;
        }
        const dvec2 expected{glm::dot(d, frame.u), face.positions[i].z};
        if (!(glm::length(face.uvs[i] - expected) <= tolerance_m)) {
            ++wrong_uv;
        }
    }
    CHECK(off_plane == 0);
    CHECK(wrong_normal == 0);
    CHECK(wrong_uv == 0);
}

// Every vertex of the mesh at height z with normal n.
void check_horizontal(const Mesh& mesh, double z, dvec3 n) {
    check_mesh_conventions(mesh);
    std::size_t wrong = 0;
    for (std::size_t i = 0; i < mesh.positions.size(); ++i) {
        if (!(std::abs(mesh.positions[i].z - z) <= tolerance_m) ||
            !(glm::length(mesh.normals[i] - n) <= unit_tolerance)) {
            ++wrong;
        }
    }
    CHECK(wrong == 0);
}

// What walls.hpp promises of every wall's mesh: each kind of surface where it says, each keeping
// the conventions of mesh.hpp, and all of them together closed and facing out of the wall.
void check_wall(const WallMesh& m, const Wall& w) {
    check_face(m.face_a, w, WallFace::a);
    check_face(m.face_b, w, WallFace::b);
    {
        INFO("top");
        check_horizontal(m.top, w.height_m, {0.0, 0.0, 1.0});
    }
    {
        INFO("bottom");
        check_horizontal(m.bottom, 0.0, {0.0, 0.0, -1.0});
    }
    {
        INFO("ends: vertical");
        check_mesh_conventions(m.ends);
        std::size_t not_horizontal = 0;
        for (const dvec3& n : m.ends.normals) {
            if (!(std::abs(n.z) <= unit_tolerance)) {
                ++not_horizontal;
            }
        }
        CHECK(not_horizontal == 0);
    }
    if (w.openings.empty()) {
        CHECK(m.reveals.indices.empty());
    } else {
        INFO("reveals");
        check_mesh_conventions(m.reveals);
    }

    const Mesh all = whole(m);
    check_mesh_conventions(all);
    check_uvs_in_metres(all);
    CHECK(is_closed(all));
    // Facing out of the wall: a closed mesh facing out has a positive volume.
    CHECK(volume(all) > 0.0);
    const Bounds b = bounds(all);
    CHECK_THAT(b.lo.z, WithinAbs(0.0, tolerance_m));
    CHECK_THAT(b.hi.z, WithinAbs(w.height_m, tolerance_m));
}

// The area of a face in m^2, divided by the wall's height: the face's length when it has no
// openings.
double face_length(const Mesh& face, double height) {
    return area(face) / height;
}

// Builds walls that must all build, and returns their meshes.
std::vector<WallMesh> build_all(const std::vector<Wall>& walls) {
    const std::vector<BuiltWall> built = wall_meshes(walls);
    REQUIRE(built.size() == walls.size());
    std::vector<WallMesh> meshes;
    for (std::size_t i = 0; i < built.size(); ++i) {
        INFO("wall " << i << ": " << built[i].problem);
        REQUIRE(built[i].mesh.has_value());
        CHECK(built[i].problem.empty());
        meshes.push_back(*built[i].mesh);
    }
    return meshes;
}

// The problem wall_mesh() throws, or "" if it builds or throws something else.
std::string thrown_problem(const Wall& w) {
    try {
        (void)wall_mesh(w);
    } catch (const std::invalid_argument& e) {
        return e.what();
    } catch (const std::exception&) {
        return {};
    }
    return {};
}

} // namespace

// ---- One wall: criterion 1 ------------------------------------------------------------------

TEST_CASE("walls, criterion 1: a 4 m long, 3 m high, 0.1 m thick wall has two faces of 12 m^2 "
          "each",
          "[geom][walls]") {
    const Wall w = straight_wall();
    const WallMesh m = wall_mesh(w);
    check_wall(m, w);

    // Each face is 4 x 3 = 12 m^2.
    CHECK_THAT(area(m.face_a), WithinAbs(12.0, measure_tolerance));
    CHECK_THAT(area(m.face_b), WithinAbs(12.0, measure_tolerance));
    // Square ends: 2 x 0.1 x 3 = 0.6 m^2; top and bottom 4 x 0.1 = 0.4 m^2 each.
    CHECK_THAT(area(m.ends), WithinAbs(0.6, measure_tolerance));
    CHECK_THAT(area(m.top), WithinAbs(0.4, measure_tolerance));
    CHECK_THAT(area(m.bottom), WithinAbs(0.4, measure_tolerance));
    // Volume 4 x 3 x 0.1 = 1.2 m^3; whole area 24 + 0.6 + 0.8 = 25.4 m^2.
    const Mesh all = whole(m);
    CHECK_THAT(volume(all), WithinAbs(1.2, measure_tolerance));
    CHECK_THAT(area(all), WithinAbs(25.4, measure_tolerance));

    // Face A at y = +0.05, face B at y = -0.05; the wall spans x from 0 to 4.
    const Bounds a = bounds(m.face_a);
    CHECK_THAT(a.lo, VecWithin(dvec3(0.0, 0.05, 0.0), tolerance_m));
    CHECK_THAT(a.hi, VecWithin(dvec3(4.0, 0.05, 3.0), tolerance_m));
    const Bounds b = bounds(m.face_b);
    CHECK_THAT(b.lo, VecWithin(dvec3(0.0, -0.05, 0.0), tolerance_m));
    CHECK_THAT(b.hi, VecWithin(dvec3(4.0, -0.05, 3.0), tolerance_m));
}

TEST_CASE("walls, criterion 1: face A's UVs are wall_face_frame()'s, u from the wall's end",
          "[geom][walls]") {
    // Face A's left end, seen facing it from +y, is the wall's end (4, 0): u = 4 - x, v = z.
    const WallMesh m = wall_mesh(straight_wall());
    std::size_t wrong = 0;
    for (std::size_t i = 0; i < m.face_a.positions.size(); ++i) {
        const dvec3& p = m.face_a.positions[i];
        if (!(glm::length(m.face_a.uvs[i] - dvec2(4.0 - p.x, p.z)) <= tolerance_m)) {
            ++wrong;
        }
    }
    CHECK(wrong == 0);
    // Face B's left end, seen from -y, is the start: u = x.
    wrong = 0;
    for (std::size_t i = 0; i < m.face_b.positions.size(); ++i) {
        const dvec3& p = m.face_b.positions[i];
        if (!(glm::length(m.face_b.uvs[i] - dvec2(p.x, p.z)) <= tolerance_m)) {
            ++wrong;
        }
    }
    CHECK(wrong == 0);
}

TEST_CASE("walls, criterion 1: with a 1 x 2.1 m door at u = 1.5 each face is 9.9 m^2 and the "
          "reveals exist",
          "[geom][walls]") {
    const Wall w = straight_wall({door});
    const WallMesh m = wall_mesh(w);
    check_wall(m, w);

    // Each face: 12 - 1 x 2.1 = 9.9 m^2. The door spans x from 1.5 to 2.5, which is u from 1.5 to
    // 2.5 on face B (u = x) and on face A (u = 4 - x) alike.
    CHECK_THAT(area(m.face_a), WithinAbs(9.9, measure_tolerance));
    CHECK_THAT(area(m.face_b), WithinAbs(9.9, measure_tolerance));

    // The reveals: two jambs 2.1 x 0.1 and a head 1 x 0.1, no sill: 0.42 + 0.1 = 0.52 m^2. The
    // jamb at x = 1.5 faces +x, into the opening, the one at x = 2.5 faces -x; the head faces
    // down.
    CHECK_THAT(area(m.reveals), WithinAbs(0.52, measure_tolerance));
    CHECK_THAT(area_facing(m.reveals, {1.0, 0.0, 0.0}), WithinAbs(0.21, measure_tolerance));
    CHECK_THAT(area_facing(m.reveals, {-1.0, 0.0, 0.0}), WithinAbs(0.21, measure_tolerance));
    CHECK_THAT(area_facing(m.reveals, {0.0, 0.0, -1.0}), WithinAbs(0.1, measure_tolerance));
    CHECK_THAT(area_facing(m.reveals, {0.0, 0.0, 1.0}), WithinAbs(0.0, measure_tolerance));
    std::size_t misplaced = 0;
    for (std::size_t t = 0; t < triangle_count(m.reveals); ++t) {
        const Triangle tri = triangle(m.reveals, t);
        const dvec3 n = winding_normal(tri);
        for (const dvec3& p : tri.p) {
            const bool ok = n.x > 0.5    ? std::abs(p.x - 1.5) <= tolerance_m
                            : n.x < -0.5 ? std::abs(p.x - 2.5) <= tolerance_m
                            : n.z < -0.5 ? std::abs(p.z - 2.1) <= tolerance_m
                                         : false;
            if (!ok) {
                ++misplaced;
            }
        }
    }
    CHECK(misplaced == 0);

    // The door reaches the floor, so the bottom is (4 - 1) x 0.1 = 0.3 m^2; the top is whole.
    CHECK_THAT(area(m.bottom), WithinAbs(0.3, measure_tolerance));
    CHECK_THAT(area(m.top), WithinAbs(0.4, measure_tolerance));

    // Closed, with volume (12 - 2.1) x 0.1 = 0.99 m^3.
    const Mesh all = whole(m);
    CHECK(is_closed(all));
    CHECK_THAT(volume(all), WithinAbs((12.0 - 2.1) * 0.1, measure_tolerance));

    // No part of either face is in the hole: no triangle's centroid lies inside the door.
    std::size_t in_hole = 0;
    for (const Mesh* face : {&m.face_a, &m.face_b}) {
        for (std::size_t t = 0; t < triangle_count(*face); ++t) {
            const dvec3 c = centroid(triangle(*face, t));
            if (c.x > 1.5 && c.x < 2.5 && c.z < 2.1) {
                ++in_hole;
            }
        }
    }
    CHECK(in_hole == 0);
}

TEST_CASE("walls, criterion 1: a window (sill above the floor) has a sill among its reveals",
          "[geom][walls]") {
    const Wall w = straight_wall({window});
    const WallMesh m = wall_mesh(w);
    check_wall(m, w);

    // Each face: 12 - 1 x 1.2 = 10.8 m^2.
    CHECK_THAT(area(m.face_a), WithinAbs(10.8, measure_tolerance));
    CHECK_THAT(area(m.face_b), WithinAbs(10.8, measure_tolerance));
    // Reveals: jambs 2 x 1.2 x 0.1 = 0.24, head 0.1 facing down, sill 0.1 facing up: 0.44 m^2.
    CHECK_THAT(area(m.reveals), WithinAbs(0.44, measure_tolerance));
    CHECK_THAT(area_facing(m.reveals, {1.0, 0.0, 0.0}), WithinAbs(0.12, measure_tolerance));
    CHECK_THAT(area_facing(m.reveals, {-1.0, 0.0, 0.0}), WithinAbs(0.12, measure_tolerance));
    CHECK_THAT(area_facing(m.reveals, {0.0, 0.0, -1.0}), WithinAbs(0.1, measure_tolerance));
    CHECK_THAT(area_facing(m.reveals, {0.0, 0.0, 1.0}), WithinAbs(0.1, measure_tolerance));
    // The sill at z = 0.9, the head at z = 2.1.
    std::size_t misplaced = 0;
    for (std::size_t t = 0; t < triangle_count(m.reveals); ++t) {
        const Triangle tri = triangle(m.reveals, t);
        const dvec3 n = winding_normal(tri);
        for (const dvec3& p : tri.p) {
            if ((n.z > 0.5 && !(std::abs(p.z - 0.9) <= tolerance_m)) ||
                (n.z < -0.5 && !(std::abs(p.z - 2.1) <= tolerance_m))) {
                ++misplaced;
            }
        }
    }
    CHECK(misplaced == 0);
    // The bottom and the top are whole.
    CHECK_THAT(area(m.bottom), WithinAbs(0.4, measure_tolerance));
    CHECK_THAT(area(m.top), WithinAbs(0.4, measure_tolerance));
    // Closed, with volume (12 - 1.2) x 0.1 = 1.08 m^3.
    const Mesh all = whole(m);
    CHECK(is_closed(all));
    CHECK_THAT(volume(all), WithinAbs(1.08, measure_tolerance));
}

TEST_CASE("walls: several openings side by side, in any order", "[geom][walls]") {
    SECTION("a window, then a door before it") {
        // A door 1 x 2.1 at 0.5 and a window 1 x 1.2 at 2.5: faces 12 - 2.1 - 1.2 = 8.7 m^2;
        // reveals 0.52 + 0.44 = 0.96 m^2; volume 0.87 m^3.
        const Wall w = straight_wall(
            {Opening{.offset_m = 2.5, .width_m = 1.0, .sill_m = 0.9, .height_m = 1.2},
             Opening{.offset_m = 0.5, .width_m = 1.0, .sill_m = 0.0, .height_m = 2.1}});
        const WallMesh m = wall_mesh(w);
        check_wall(m, w);
        CHECK_THAT(area(m.face_a), WithinAbs(8.7, measure_tolerance));
        CHECK_THAT(area(m.face_b), WithinAbs(8.7, measure_tolerance));
        CHECK_THAT(area(m.reveals), WithinAbs(0.96, measure_tolerance));
        CHECK_THAT(volume(whole(m)), WithinAbs(0.87, measure_tolerance));
    }
}

TEST_CASE("walls: an opening may reach the wall's top", "[geom][walls]") {
    // walls.hpp: the top "is at most the wall's height". A notch 1 m wide from 1 m to the top,
    // 3 m: faces 12 - 2 = 10 m^2; the top (4 - 1) x 0.1 = 0.3 m^2; reveals two jambs 2 x 0.1 and
    // a sill 1 x 0.1, 0.5 m^2; volume 1.0 m^3.
    const Wall w =
        straight_wall({Opening{.offset_m = 1.5, .width_m = 1.0, .sill_m = 1.0, .height_m = 2.0}});
    const WallMesh m = wall_mesh(w);
    check_wall(m, w);
    CHECK_THAT(area(m.face_a), WithinAbs(10.0, measure_tolerance));
    CHECK_THAT(area(m.top), WithinAbs(0.3, measure_tolerance));
    CHECK_THAT(area(m.reveals), WithinAbs(0.5, measure_tolerance));
    CHECK_THAT(volume(whole(m)), WithinAbs(1.0, measure_tolerance));
}

TEST_CASE("walls: a wall at an angle, off the origin, with a door", "[geom][walls]") {
    // From (1, 2) to (4.2, 4.4): 3.2 along x and 2.4 along y, so 4 m long (3-4-5 triangle times
    // 0.8). Faces and volume as for the wall along x; UVs and planes from wall_face_frame().
    const Wall w = wall_from({1.0, 2.0}, {4.2, 4.4}, height_m, thickness_m, {door});
    const WallMesh m = wall_mesh(w);
    check_wall(m, w);
    CHECK_THAT(area(m.face_a), WithinAbs(9.9, measure_tolerance));
    CHECK_THAT(area(m.face_b), WithinAbs(9.9, measure_tolerance));
    CHECK_THAT(area(m.reveals), WithinAbs(0.52, measure_tolerance));
    CHECK_THAT(volume(whole(m)), WithinAbs(0.99, measure_tolerance));

    // Face B's u runs from the start: the door's jambs are at u = 1.5 and 2.5 on it. Every vertex
    // of face B with u strictly between them is above the door's top, 2.1 m.
    const FaceFrame b = wall_face_frame(w.start_m, w.end_m, w.thickness_m, WallFace::b);
    std::size_t in_door = 0;
    for (std::size_t i = 0; i < m.face_b.positions.size(); ++i) {
        const double u = glm::dot(m.face_b.positions[i] - b.origin, b.u);
        if (u > 1.5 + tolerance_m && u < 2.5 - tolerance_m &&
            m.face_b.positions[i].z < 2.1 - tolerance_m) {
            ++in_door;
        }
    }
    CHECK(in_door == 0);
}

TEST_CASE("walls: wall_mesh() of one wall is wall_meshes() of that wall alone", "[geom][walls]") {
    const Wall w = wall_from({1.0, 2.0}, {4.2, 4.4}, height_m, thickness_m, {door});
    const WallMesh one = wall_mesh(w);
    const std::vector<WallMesh> all = build_all({w});
    REQUIRE(all.size() == 1);
    CHECK_THAT(area(all[0].face_a), WithinAbs(area(one.face_a), measure_tolerance));
    CHECK_THAT(area(all[0].face_b), WithinAbs(area(one.face_b), measure_tolerance));
    CHECK_THAT(area(all[0].ends), WithinAbs(area(one.ends), measure_tolerance));
    CHECK_THAT(area(all[0].reveals), WithinAbs(area(one.reveals), measure_tolerance));
    CHECK_THAT(volume(whole(all[0])), WithinAbs(volume(whole(one)), measure_tolerance));
}

TEST_CASE("walls: wall_meshes() of no walls is empty", "[geom][walls]") {
    CHECK(wall_meshes(std::vector<Wall>{}).empty());
}

// ---- Two walls at a corner: criterion 2 -------------------------------------------------------

TEST_CASE("walls, criterion 2: two walls sharing an endpoint at 90, 45 and 135 degrees are "
          "mitred, with no gap and no overlap",
          "[geom][walls][accuracy]") {
    const double angle_deg = GENERATE(90.0, 45.0, 135.0);
    // Whether the first wall runs away from the corner (both start there) or into it.
    const bool first_starts_at_corner = GENERATE(false, true);
    INFO("angle " << angle_deg
                  << " degrees; first wall starts at the corner: " << first_starts_at_corner);
    const double theta = angle_deg * pi / 180.0;

    // The corner off the origin, so that nothing is exact by accident. The first wall lies along
    // +x from the corner, the second at theta from it, anticlockwise.
    const dvec2 corner{1.0, 2.0};
    constexpr double l1 = 4.0;
    constexpr double l2 = 3.0;
    const dvec2 far1 = corner + dvec2(l1, 0.0);
    const dvec2 far2 = corner + l2 * dvec2(std::cos(theta), std::sin(theta));
    const Wall w1 = first_starts_at_corner ? wall_from(corner, far1) : wall_from(far1, corner);
    const Wall w2 = wall_from(corner, far2);

    const std::vector<WallMesh> m = build_all({w1, w2});
    REQUIRE(m.size() == 2);
    check_wall(m[0], w1);
    check_wall(m[1], w2);
    const Mesh whole1 = whole(m[0]);
    const Mesh whole2 = whole(m[1]);
    CHECK(is_closed(whole1));
    CHECK(is_closed(whole2));

    // Mitred with equal thickness, each wall is in plan a trapezoid between its faces, its inner
    // face (L - (t/2) cot(theta/2)) long and its outer face (L + (t/2) cot(theta/2)), so its plan
    // area is L t and its volume L t h. Together the corner is filled once: the summed volume is
    // (L1 + L2) t h. Tolerance: the issue's 1e-9 m^3.
    const double t = thickness_m;
    const double h = height_m;
    CHECK_THAT(volume(whole1), WithinAbs(l1 * t * h, measure_tolerance));
    CHECK_THAT(volume(whole2), WithinAbs(l2 * t * h, measure_tolerance));
    CHECK_THAT(volume(whole1) + volume(whole2), WithinAbs((l1 + l2) * t * h, measure_tolerance));

    // Face lengths: the face inside the angle is shortened by (t/2) cot(theta/2), the one outside
    // lengthened by as much. The inside is towards the bisector of the angle.
    const double cut = (t / 2.0) / std::tan(theta / 2.0);
    const dvec2 bisector{std::cos(theta / 2.0), std::sin(theta / 2.0)};
    const auto check_lengths = [&](const WallMesh& wm, const Wall& w, double l) {
        const FaceFrame a = wall_face_frame(w.start_m, w.end_m, w.thickness_m, WallFace::a);
        const bool a_inside = glm::dot(dvec2(a.normal), bisector) > 0.0;
        const Mesh& inner = a_inside ? wm.face_a : wm.face_b;
        const Mesh& outer = a_inside ? wm.face_b : wm.face_a;
        CHECK_THAT(face_length(inner, h), WithinAbs(l - cut, measure_tolerance));
        CHECK_THAT(face_length(outer, h), WithinAbs(l + cut, measure_tolerance));
        // One square free end, t h, and one cut along the mitre, t / sin(theta/2) wide.
        CHECK_THAT(area(wm.ends),
                   WithinAbs(t * h + t * h / std::sin(theta / 2.0), measure_tolerance));
        // The top is the plan: L t.
        CHECK_THAT(area(wm.top), WithinAbs(l * t, measure_tolerance));
    };
    {
        INFO("first wall");
        check_lengths(m[0], w1, l1);
    }
    {
        INFO("second wall");
        check_lengths(m[1], w2, l2);
    }

    // No gap and no overlap: both walls' joint ends run between the same two points, the inner
    // corner (t/2) / sin(theta/2) along the bisector from the corner and the outer corner as far
    // the other way, at the bottom and at the top.
    const std::array<dvec2, 2> joint =
        joint_corners(corner, dvec2(-1.0, 0.0), direction(corner, far2), t);
    CHECK_THAT(glm::length(joint[0] - corner), WithinAbs((t / 2.0) / std::sin(theta / 2.0), 1e-12));
    for (const dvec2& p : joint) {
        for (const double z : {0.0, h}) {
            INFO("joint corner " << Catch::StringMaker<dvec3>::convert(dvec3(p, z)));
            CHECK(has_point(m[0].ends, dvec3(p, z)));
            CHECK(has_point(m[1].ends, dvec3(p, z)));
        }
    }
}

TEST_CASE("walls, criterion 2: face A's UVs reach past the centre line into the joint",
          "[geom][walls]") {
    // The first wall runs from (4, 0) to the corner (0, 0), along -x, so its face A is on -y,
    // outside the 90 degree corner with the wall from (0, 0) to (0, 3). Face A's u runs from the
    // wall's end, the corner, towards its start: u = x, and the face reaches to x = -t/2 at the
    // joint, so u runs from -0.05 to 4.
    const Wall w1 = wall_from({4.0, 0.0}, {0.0, 0.0});
    const Wall w2 = wall_from({0.0, 0.0}, {0.0, 3.0});
    const std::vector<WallMesh> m = build_all({w1, w2});
    REQUIRE(m.size() == 2);
    double u_lo = infinity;
    double u_hi = -infinity;
    std::size_t wrong = 0;
    for (std::size_t i = 0; i < m[0].face_a.positions.size(); ++i) {
        const dvec3& p = m[0].face_a.positions[i];
        const dvec2& uv = m[0].face_a.uvs[i];
        u_lo = std::min(u_lo, uv.x);
        u_hi = std::max(u_hi, uv.x);
        if (!(glm::length(uv - dvec2(p.x, p.z)) <= tolerance_m)) {
            ++wrong;
        }
    }
    CHECK(wrong == 0);
    CHECK_THAT(u_lo, WithinAbs(-0.05, tolerance_m));
    CHECK_THAT(u_hi, WithinAbs(4.0, tolerance_m));
}

TEST_CASE("walls, criterion 2: at 90 degrees the inside face is L - t/2 long and the outside "
          "L + t/2",
          "[geom][walls]") {
    // The first wall from (4, 0) to (0, 0): face A (-y) outside, face B (+y) inside. The second
    // from (0, 0) to (0, 3): left is -x, so face A outside, face B inside. t = 0.1, h = 3.
    const Wall w1 = wall_from({4.0, 0.0}, {0.0, 0.0});
    const Wall w2 = wall_from({0.0, 0.0}, {0.0, 3.0});
    const std::vector<WallMesh> m = build_all({w1, w2});
    REQUIRE(m.size() == 2);
    CHECK_THAT(face_length(m[0].face_b, height_m), WithinAbs(4.0 - 0.05, measure_tolerance));
    CHECK_THAT(face_length(m[0].face_a, height_m), WithinAbs(4.0 + 0.05, measure_tolerance));
    CHECK_THAT(face_length(m[1].face_b, height_m), WithinAbs(3.0 - 0.05, measure_tolerance));
    CHECK_THAT(face_length(m[1].face_a, height_m), WithinAbs(3.0 + 0.05, measure_tolerance));
    // The inner corner (0.05, 0.05) and the outer (-0.05, -0.05).
    for (const Mesh* ends : {&m[0].ends, &m[1].ends}) {
        CHECK(has_point(*ends, {0.05, 0.05, 0.0}));
        CHECK(has_point(*ends, {0.05, 0.05, 3.0}));
        CHECK(has_point(*ends, {-0.05, -0.05, 0.0}));
        CHECK(has_point(*ends, {-0.05, -0.05, 3.0}));
    }
}

TEST_CASE("walls, criterion 2: two walls of different thickness at 90 degrees, no gap and no "
          "overlap",
          "[geom][walls][accuracy]") {
    // The first wall from (4, 0) to (0, 0), t1 = 0.1; the second from (0, 0) to (0, 3),
    // t2 = 0.2. Their faces meet at the inner corner (t2/2, t1/2) = (0.1, 0.05) and the outer
    // (-0.1, -0.05). Together they cover, in plan, the rectangle x in [-0.1, 4], y in
    // [-0.05, 0.05] and the rectangle x in [-0.1, 0.1], y in [0.05, 3]:
    //   t1 (L1 + t2/2) + t2 (L2 - t1/2) = t1 L1 + t2 L2 = 0.4 + 0.6 = 1 m^2,
    // and cut along the joint from corner to corner, each wall's own trapezoid is L t: 0.4 and
    // 0.6 m^2. Volumes times h = 3: 1.2 and 1.8, summed 3 m^3, within the issue's 1e-9 m^3.
    const Wall w1 = wall_from({4.0, 0.0}, {0.0, 0.0}, height_m, 0.1);
    const Wall w2 = wall_from({0.0, 0.0}, {0.0, 3.0}, height_m, 0.2);
    const std::vector<WallMesh> m = build_all({w1, w2});
    REQUIRE(m.size() == 2);
    check_wall(m[0], w1);
    check_wall(m[1], w2);
    const double v1 = volume(whole(m[0]));
    const double v2 = volume(whole(m[1]));
    CHECK_THAT(v1 + v2, WithinAbs(3.0, measure_tolerance));
    CHECK_THAT(v1, WithinAbs(1.2, measure_tolerance));
    CHECK_THAT(v2, WithinAbs(1.8, measure_tolerance));
    // Inside faces (B for both) shortened by the other wall's half thickness, outside ones
    // lengthened by it.
    CHECK_THAT(face_length(m[0].face_b, height_m), WithinAbs(4.0 - 0.1, measure_tolerance));
    CHECK_THAT(face_length(m[0].face_a, height_m), WithinAbs(4.0 + 0.1, measure_tolerance));
    CHECK_THAT(face_length(m[1].face_b, height_m), WithinAbs(3.0 - 0.05, measure_tolerance));
    CHECK_THAT(face_length(m[1].face_a, height_m), WithinAbs(3.0 + 0.05, measure_tolerance));
    for (const Mesh* ends : {&m[0].ends, &m[1].ends}) {
        for (const double z : {0.0, height_m}) {
            CHECK(has_point(*ends, {0.1, 0.05, z}));
            CHECK(has_point(*ends, {-0.1, -0.05, z}));
        }
    }
}

TEST_CASE("walls: two walls in a straight line are joined square, as one long wall",
          "[geom][walls][accuracy]") {
    // From (-3, 0) to (0, 0) and on to (3, 0): the joint is the cut x = 0, from (0, -0.05) to
    // (0, 0.05). Each face 3 x 3 = 9 m^2, each end mesh two cuts 0.1 x 3 = 0.6 m^2, each volume
    // 0.9 m^3.
    const Wall w1 = wall_from({-3.0, 0.0}, {0.0, 0.0});
    const Wall w2 = wall_from({0.0, 0.0}, {3.0, 0.0});
    const std::vector<WallMesh> m = build_all({w1, w2});
    REQUIRE(m.size() == 2);
    for (std::size_t i = 0; i < 2; ++i) {
        INFO("wall " << i);
        check_wall(m[i], i == 0 ? w1 : w2);
        CHECK_THAT(area(m[i].face_a), WithinAbs(9.0, measure_tolerance));
        CHECK_THAT(area(m[i].face_b), WithinAbs(9.0, measure_tolerance));
        CHECK_THAT(area(m[i].ends), WithinAbs(0.6, measure_tolerance));
        CHECK_THAT(volume(whole(m[i])), WithinAbs(0.9, measure_tolerance));
        CHECK(has_point(m[i].ends, {0.0, 0.05, 0.0}));
        CHECK(has_point(m[i].ends, {0.0, -0.05, 3.0}));
    }
}

// ---- Three and four walls at a point ----------------------------------------------------------

TEST_CASE("walls: three walls meeting like a T fill the junction once", "[geom][walls][accuracy]") {
    // The bar from (-3, 0) through (0, 0) to (3, 0), as two walls, and the stem from (0, 0) to
    // (0, 3), all 0.1 thick and 3 high. Around the joint each face meets the facing face of its
    // neighbour: the bar's +y faces meet the stem's faces at (-0.05, 0.05) and (0.05, 0.05), and
    // the bar's -y faces meet each other along y = -0.05. Whatever the cut inside, together they
    // cover in plan the bar, 6 x 0.1, and the stem above it, 0.1 x (3 - 0.05):
    //   0.6 + 0.295 = 0.895 m^2 = t (L1 + L2 + L3) - t^2 / 2,
    // so the summed volume is 0.895 x 3 = 2.685 m^3, within the issue's 1e-9 m^3.
    const Wall w1 = wall_from({-3.0, 0.0}, {0.0, 0.0});
    const Wall w2 = wall_from({0.0, 0.0}, {3.0, 0.0});
    const Wall w3 = wall_from({0.0, 0.0}, {0.0, 3.0});
    const std::vector<WallMesh> m = build_all({w1, w2, w3});
    REQUIRE(m.size() == 3);
    const std::array<const Wall*, 3> walls{&w1, &w2, &w3};
    double summed = 0.0;
    for (std::size_t i = 0; i < 3; ++i) {
        INFO("wall " << i);
        check_wall(m[i], *walls[i]);
        CHECK(is_closed(whole(m[i])));
        summed += volume(whole(m[i]));
    }
    const double t = thickness_m;
    CHECK_THAT(summed, WithinAbs((t * 9.0 - t * t / 2.0) * height_m, measure_tolerance));

    // The faces on the stem's side of the bar (face A of both bar walls, which run along +x) end
    // at the stem's faces: 3 - 0.05 long. Both of the stem's faces end at the bar's: 3 - 0.05.
    CHECK_THAT(face_length(m[0].face_a, height_m), WithinAbs(2.95, measure_tolerance));
    CHECK_THAT(face_length(m[1].face_a, height_m), WithinAbs(2.95, measure_tolerance));
    CHECK_THAT(face_length(m[2].face_a, height_m), WithinAbs(2.95, measure_tolerance));
    CHECK_THAT(face_length(m[2].face_b, height_m), WithinAbs(2.95, measure_tolerance));
    // The bar's other side runs unbroken from x = -3 to 3.
    CHECK_THAT(face_length(m[0].face_b, height_m) + face_length(m[1].face_b, height_m),
               WithinAbs(6.0, measure_tolerance));
    // The stem's corners at the bar.
    for (const double z : {0.0, height_m}) {
        CHECK(has_point(m[2].ends, {-0.05, 0.05, z}));
        CHECK(has_point(m[2].ends, {0.05, 0.05, z}));
        CHECK(has_point(m[0].ends, {-0.05, 0.05, z}));
        CHECK(has_point(m[1].ends, {0.05, 0.05, z}));
    }
}

TEST_CASE("walls: four walls meeting in a cross fill the junction once",
          "[geom][walls][accuracy]") {
    // Four walls from (0, 0) along +x, +y, -x and -y, 3, 2, 2.5 and 1.5 m long, 0.1 thick, 3
    // high, listed out of angular order. Each face meets its neighbour's at (+-0.05, +-0.05), so
    // every face is L - 0.05 long; together they cover in plan the bar along x, 5.5 x 0.1, and
    // the bar along y, 3.5 x 0.1, which share the square 0.1 x 0.1 at the centre:
    //   0.55 + 0.35 - 0.01 = 0.89 m^2 = t (sum L) - t^2; volume 2.67 m^3.
    const std::vector<Wall> walls{
        wall_from({0.0, 0.0}, {3.0, 0.0}), wall_from({0.0, 0.0}, {-2.5, 0.0}),
        wall_from({0.0, 0.0}, {0.0, 2.0}), wall_from({0.0, 0.0}, {0.0, -1.5})};
    const std::array<double, 4> lengths{3.0, 2.5, 2.0, 1.5};
    const std::vector<WallMesh> m = build_all(walls);
    REQUIRE(m.size() == 4);
    double summed = 0.0;
    for (std::size_t i = 0; i < 4; ++i) {
        INFO("wall " << i);
        check_wall(m[i], walls[i]);
        summed += volume(whole(m[i]));
        CHECK_THAT(face_length(m[i].face_a, height_m),
                   WithinAbs(lengths[i] - 0.05, measure_tolerance));
        CHECK_THAT(face_length(m[i].face_b, height_m),
                   WithinAbs(lengths[i] - 0.05, measure_tolerance));
    }
    CHECK_THAT(summed, WithinAbs(0.89 * height_m, measure_tolerance));
}

// ---- The walls of an L-shaped room: criterion 3 -----------------------------------------------

TEST_CASE("walls, criterion 3: the six walls of an L-shaped room form a closed outline, each "
          "wall closed",
          "[geom][walls][accuracy]") {
    // The outline (0, 0), (6, 0), (6, 3), (3, 3), (3, 6), (0, 6), anticlockwise, a wall from each
    // point to the next and from the last back to the first. Perimeter 6 + 3 + 3 + 3 + 3 + 6 = 24
    // m. With equal thickness and mitres at both ends, each wall's plan is L t (the mitres shorten
    // one face and lengthen the other by as much), so the walls together are 24 t in plan: the
    // band between the outline offset by t/2 either way, whose areas differ by perimeter x t for a
    // right-angled outline (the corner terms, +-(t/2)^2 per corner, cancel). Volume 24 x 0.1 x 3 =
    // 7.2 m^3, within the issue's 1e-9 m^3.
    const std::array<dvec2, 6> outline{
        {{0.0, 0.0}, {6.0, 0.0}, {6.0, 3.0}, {3.0, 3.0}, {3.0, 6.0}, {0.0, 6.0}}};
    const std::array<double, 6> lengths{6.0, 3.0, 3.0, 3.0, 3.0, 6.0};
    std::vector<Wall> walls;
    for (std::size_t i = 0; i < outline.size(); ++i) {
        walls.push_back(wall_from(outline[i], outline[(i + 1) % outline.size()]));
    }
    const std::vector<WallMesh> m = build_all(walls);
    REQUIRE(m.size() == 6);

    const double t = thickness_m;
    const double h = height_m;
    double summed = 0.0;
    double inside_faces_m2 = 0.0;
    double outside_faces_m2 = 0.0;
    for (std::size_t i = 0; i < 6; ++i) {
        INFO("wall " << i);
        check_wall(m[i], walls[i]);
        const Mesh all = whole(m[i]);
        CHECK(is_closed(all));
        CHECK_THAT(volume(all), WithinAbs(lengths[i] * t * h, measure_tolerance));
        summed += volume(all);
        inside_faces_m2 += area(m[i].face_a);
        outside_faces_m2 += area(m[i].face_b);
    }
    CHECK_THAT(summed, WithinAbs(24.0 * t * h, measure_tolerance));

    // Face A is inside (the outline runs anticlockwise). The inside faces trace the outline offset
    // inwards by t/2, the outside ones outwards: each of the 5 convex corners changes the length
    // by t/2 on each of its two sides, each of the 1 reflex corner by -t/2, so the inside is
    // 24 - (5 - 1) t = 23.6 m long and the outside 24 + 4 t = 24.4 m. Times h = 3.
    CHECK_THAT(inside_faces_m2, WithinAbs(23.6 * h, measure_tolerance));
    CHECK_THAT(outside_faces_m2, WithinAbs(24.4 * h, measure_tolerance));

    // Closed outline, no gap: at every point of the outline, the two walls that meet there share
    // both corners of their joint, at the bottom and the top.
    for (std::size_t i = 0; i < 6; ++i) {
        const std::size_t before = (i + 5) % 6;
        const dvec2 p = outline[i];
        const std::array<dvec2, 2> joint =
            joint_corners(p, direction(outline[before], p), direction(p, outline[(i + 1) % 6]), t);
        for (const dvec2& q : joint) {
            for (const double z : {0.0, h}) {
                INFO("corner " << i << ", joint point "
                               << Catch::StringMaker<dvec3>::convert(dvec3(q, z)));
                CHECK(has_point(m[before].ends, dvec3(q, z)));
                CHECK(has_point(m[i].ends, dvec3(q, z)));
            }
        }
        // Both ends of every wall are mitred: two cuts of t sqrt(2) x h.
        CHECK_THAT(area(m[i].ends), WithinAbs(2.0 * t * std::sqrt(2.0) * h, measure_tolerance));
    }
}

// ---- Rejections: criterion 4 ------------------------------------------------------------------

namespace {

struct BadWall {
    const char* what;
    Wall wall;
};

std::vector<BadWall> bad_walls() {
    const auto with = [](std::vector<Opening> openings) {
        return straight_wall(std::move(openings));
    };
    const auto op = [](double offset, double width, double sill, double height) {
        return Opening{.offset_m = offset, .width_m = width, .sill_m = sill, .height_m = height};
    };
    return {
        // Openings outside the wall.
        {"an opening beyond the wall's end", with({op(3.5, 1.0, 0.0, 2.1)})},
        {"an opening far beyond the wall's end", with({op(1e300, 1.0, 0.0, 2.1)})},
        {"an opening ending exactly at the wall's end", with({op(3.0, 1.0, 0.0, 2.1)})},
        {"an opening starting exactly at the wall's start", with({op(0.0, 1.0, 0.0, 2.1)})},
        {"an opening at a negative offset", with({op(-0.5, 1.0, 0.0, 2.1)})},
        {"an opening wider than the wall", with({op(0.5, 10.0, 0.0, 2.1)})},
        {"a door above the wall's top", with({op(1.5, 1.0, 0.0, 3.2)})},
        {"a window above the wall's top", with({op(1.5, 1.0, 2.0, 1.5)})},
        {"a window whose sill is above the wall's top", with({op(1.5, 1.0, 3.5, 0.5)})},
        // Overlapping or touching openings.
        {"two overlapping openings", with({op(1.0, 1.0, 0.0, 2.1), op(1.5, 1.0, 0.5, 1.0)})},
        {"an opening inside another", with({op(1.0, 2.0, 0.0, 2.5), op(1.5, 0.5, 0.5, 1.0)})},
        {"two equal openings", with({op(1.0, 1.0, 0.0, 2.1), op(1.0, 1.0, 0.0, 2.1)})},
        {"two openings touching side by side",
         with({op(0.5, 1.0, 0.0, 2.1), op(1.5, 1.0, 0.0, 2.1)})},
        // Openings may not share any stretch of the wall's length, even with wall between them
        // (walls.hpp): a window above a door is not supported.
        {"a window above a door, with wall between",
         with({op(1.5, 1.0, 0.0, 2.0), op(1.5, 1.0, 2.2, 0.6)})},
        {"two openings touching one above the other",
         with({op(1.0, 1.0, 0.0, 1.0), op(1.0, 1.0, 1.0, 1.0)})},
        {"two openings touching at a corner",
         with({op(0.5, 1.0, 0.0, 1.0), op(1.5, 1.0, 1.0, 1.0)})},
        {"two overlapping openings listed in reverse order",
         with({op(1.5, 1.0, 0.5, 1.0), op(1.0, 1.0, 0.0, 2.1)})},
        // Openings with bad sizes.
        {"an opening of zero width", with({op(1.5, 0.0, 0.0, 2.1)})},
        {"an opening of negative width", with({op(1.5, -1.0, 0.0, 2.1)})},
        {"an opening of zero height", with({op(1.5, 1.0, 0.0, 0.0)})},
        {"an opening of negative height", with({op(1.5, 1.0, 1.0, -0.5)})},
        {"an opening with a negative sill", with({op(1.5, 1.0, -0.1, 2.1)})},
        {"an opening at a NaN offset", with({op(not_a_number, 1.0, 0.0, 2.1)})},
        {"an opening at an infinite offset", with({op(infinity, 1.0, 0.0, 2.1)})},
        {"an opening of NaN width", with({op(1.5, not_a_number, 0.0, 2.1)})},
        {"an opening of infinite width", with({op(1.5, infinity, 0.0, 2.1)})},
        {"an opening with a NaN sill", with({op(1.5, 1.0, not_a_number, 1.0)})},
        {"an opening of NaN height", with({op(1.5, 1.0, 0.0, not_a_number)})},
        {"an opening of infinite height", with({op(1.5, 1.0, 0.0, infinity)})},
        // Bad walls.
        {"zero thickness", wall_from({0.0, 0.0}, {4.0, 0.0}, height_m, 0.0)},
        {"negative thickness", wall_from({0.0, 0.0}, {4.0, 0.0}, height_m, -0.1)},
        {"NaN thickness", wall_from({0.0, 0.0}, {4.0, 0.0}, height_m, not_a_number)},
        {"infinite thickness", wall_from({0.0, 0.0}, {4.0, 0.0}, height_m, infinity)},
        {"zero height", wall_from({0.0, 0.0}, {4.0, 0.0}, 0.0)},
        {"negative height", wall_from({0.0, 0.0}, {4.0, 0.0}, -3.0)},
        {"NaN height", wall_from({0.0, 0.0}, {4.0, 0.0}, not_a_number)},
        {"infinite height", wall_from({0.0, 0.0}, {4.0, 0.0}, infinity)},
        {"equal ends", wall_from({1.0, 2.0}, {1.0, 2.0})},
        {"a NaN start", wall_from({not_a_number, 0.0}, {4.0, 0.0})},
        {"an infinite end", wall_from({0.0, 0.0}, {4.0, infinity})},
    };
}

} // namespace

TEST_CASE("walls, criterion 4: an opening outside its wall or overlapping another, and other bad "
          "walls, are rejected with a message",
          "[geom][walls]") {
    for (const BadWall& bad : bad_walls()) {
        INFO(bad.what);
        const std::vector<BuiltWall> built = wall_meshes(std::vector<Wall>{bad.wall});
        REQUIRE(built.size() == 1);
        CHECK_FALSE(built[0].mesh.has_value());
        CHECK_FALSE(built[0].problem.empty());

        // wall_mesh() throws std::invalid_argument "with the problem wall_meshes() would give":
        // its message contains that problem (it may name the function before it).
        CHECK_THROWS_AS(wall_mesh(bad.wall), std::invalid_argument);
        const std::string thrown = thrown_problem(bad.wall);
        CHECK_FALSE(thrown.empty());
        INFO("thrown: " << thrown << "\nproblem: " << built[0].problem);
        CHECK(thrown.find(built[0].problem) != std::string::npos);
    }
}

TEST_CASE("walls, criterion 4: a valid wall next to a bad one still builds", "[geom][walls]") {
    // Walls apart from the bad one, before and after it in the list: they build as they would
    // alone.
    const Wall before = wall_from({0.0, 10.0}, {4.0, 10.0});
    const Wall after = wall_from({0.0, -10.0}, {4.0, -10.0}, height_m, thickness_m, {door});
    for (const BadWall& bad : bad_walls()) {
        INFO(bad.what);
        const std::vector<BuiltWall> built =
            wall_meshes(std::vector<Wall>{before, bad.wall, after});
        REQUIRE(built.size() == 3);
        CHECK_FALSE(built[1].mesh.has_value());
        CHECK_FALSE(built[1].problem.empty());
        REQUIRE(built[0].mesh.has_value());
        CHECK(built[0].problem.empty());
        REQUIRE(built[2].mesh.has_value());
        CHECK(built[2].problem.empty());
        CHECK_THAT(volume(whole(*built[0].mesh)), WithinAbs(1.2, measure_tolerance));
        CHECK_THAT(volume(whole(*built[2].mesh)), WithinAbs(0.99, measure_tolerance));
    }
}

TEST_CASE("walls, criterion 4: a wall too thin or with no height is left out of its joints",
          "[geom][walls]") {
    // The good wall from (4, 0) to (0, 0); at (0, 0) a wall of zero thickness to (0, 3). The bad
    // wall is left out, as if it were not there, so the good one's end at (0, 0) is square: two
    // square ends, 2 x 0.1 x 3 = 0.6 m^2, and faces 4 x 3 = 12 m^2.
    const Wall good = wall_from({4.0, 0.0}, {0.0, 0.0});
    const Wall bad = wall_from({0.0, 0.0}, {0.0, 3.0}, height_m, 0.0);
    const std::vector<BuiltWall> built = wall_meshes(std::vector<Wall>{good, bad});
    REQUIRE(built.size() == 2);
    CHECK_FALSE(built[1].mesh.has_value());
    CHECK_FALSE(built[1].problem.empty());
    REQUIRE(built[0].mesh.has_value());
    check_wall(*built[0].mesh, good);
    CHECK_THAT(area(built[0].mesh->ends), WithinAbs(0.6, measure_tolerance));
    CHECK_THAT(area(built[0].mesh->face_a), WithinAbs(12.0, measure_tolerance));
    CHECK_THAT(area(built[0].mesh->face_b), WithinAbs(12.0, measure_tolerance));
}

TEST_CASE("walls, criterion 4: an opening reaching into a joint is rejected, and its wall still "
          "shapes the joint",
          "[geom][walls]") {
    // The first wall from (4, 0) to the corner (0, 0), the second from there to (0, 3), 0.1 thick:
    // the first wall's inside face ends 0.05 m from the corner, 3.95 m along its centre line from
    // its start. An opening from 3.0 to 3.97 reaches into the joint (alone, with a square end at
    // 4 m, the same wall would build).
    const Opening into_joint{.offset_m = 3.0, .width_m = 0.97, .sill_m = 0.0, .height_m = 2.1};
    const Wall w1 = wall_from({4.0, 0.0}, {0.0, 0.0}, height_m, thickness_m, {into_joint});
    const Wall w2 = wall_from({0.0, 0.0}, {0.0, 3.0});
    CHECK_NOTHROW(wall_mesh(w1));

    const std::vector<BuiltWall> built = wall_meshes(std::vector<Wall>{w1, w2});
    REQUIRE(built.size() == 2);
    CHECK_FALSE(built[0].mesh.has_value());
    CHECK_FALSE(built[0].problem.empty());
    // The second wall is still mitred against the first: one square end 0.1 x 3 and one cut
    // 0.1 sqrt(2) x 3; its inside face 3 - 0.05 long.
    REQUIRE(built[1].mesh.has_value());
    check_wall(*built[1].mesh, w2);
    CHECK_THAT(area(built[1].mesh->ends), WithinAbs(0.3 + 0.3 * std::sqrt(2.0), measure_tolerance));
    CHECK_THAT(face_length(built[1].mesh->face_b, height_m), WithinAbs(2.95, measure_tolerance));

    SECTION("an opening that stops short of the joint builds") {
        // From 3.0 to 3.9, before the inside face's end at 3.95. The inside face (B) is
        // 3.95 x 3 - 0.9 x 2.1 = 9.96 m^2.
        const Opening short_of{.offset_m = 3.0, .width_m = 0.9, .sill_m = 0.0, .height_m = 2.1};
        const Wall ok = wall_from({4.0, 0.0}, {0.0, 0.0}, height_m, thickness_m, {short_of});
        const std::vector<WallMesh> m = build_all({ok, w2});
        check_wall(m[0], ok);
        CHECK_THAT(area(m[0].face_b), WithinAbs(3.95 * 3.0 - 0.9 * 2.1, measure_tolerance));
        CHECK_THAT(volume(whole(m[0])) + volume(whole(m[1])),
                   WithinAbs((7.0 * 3.0 - 0.9 * 2.1) * thickness_m, measure_tolerance));
    }
}

TEST_CASE("walls, criterion 4: two walls running from a joint in the same direction are "
          "rejected",
          "[geom][walls]") {
    SECTION("both start at the joint") {
        const std::vector<BuiltWall> built = wall_meshes(std::vector<Wall>{
            wall_from({0.0, 0.0}, {4.0, 0.0}), wall_from({0.0, 0.0}, {2.0, 0.0})});
        REQUIRE(built.size() == 2);
        for (const BuiltWall& b : built) {
            CHECK_FALSE(b.mesh.has_value());
            CHECK_FALSE(b.problem.empty());
        }
    }
    SECTION("one arrives at the joint and the other doubles back along it") {
        const std::vector<BuiltWall> built = wall_meshes(std::vector<Wall>{
            wall_from({4.0, 0.0}, {0.0, 0.0}), wall_from({0.0, 0.0}, {2.0, 0.0})});
        REQUIRE(built.size() == 2);
        for (const BuiltWall& b : built) {
            CHECK_FALSE(b.mesh.has_value());
            CHECK_FALSE(b.problem.empty());
        }
    }
}

TEST_CASE("walls, criterion 4: a wall too short for the angle of its joint is rejected",
          "[geom][walls]") {
    // The first wall from (1, 0) to (0, 0); the second 0.1 m long from (0, 0) at 10 degrees to
    // it, both 0.1 thick. The second's inside face would be 0.1 - 0.05 cot(5 degrees) = 0.1 -
    // 0.57 < 0 long: rejected. The first's inside face is 1 - 0.57 = 0.43 m: it builds.
    const double theta = 10.0 * pi / 180.0;
    const Wall w1 = wall_from({1.0, 0.0}, {0.0, 0.0});
    const Wall w2 = wall_from({0.0, 0.0}, 0.1 * dvec2(std::cos(theta), std::sin(theta)));
    const std::vector<BuiltWall> built = wall_meshes(std::vector<Wall>{w1, w2});
    REQUIRE(built.size() == 2);
    CHECK_FALSE(built[1].mesh.has_value());
    CHECK_FALSE(built[1].problem.empty());
    REQUIRE(built[0].mesh.has_value());
    CHECK(built[0].problem.empty());
    check_wall(*built[0].mesh, w1);
    // Mitred or not, a wall of equal thickness at both ends is L t h: 1 x 0.1 x 3.
    CHECK_THAT(volume(whole(*built[0].mesh)), WithinAbs(0.3, measure_tolerance));
}

// ---- Which ends are joined ---------------------------------------------------------------------

TEST_CASE("walls: ends are joined only where they are exactly equal", "[geom][walls]") {
    // The second wall starts 1e-12 m from the first's end: not joined, so both have square ends,
    // 2 x 0.1 x 3 = 0.6 m^2, and full faces; they overlap, which is allowed.
    const Wall w1 = wall_from({4.0, 0.0}, {0.0, 0.0});
    const Wall w2 = wall_from({0.0, 1e-12}, {0.0, 3.0});
    const std::vector<WallMesh> m = build_all({w1, w2});
    REQUIRE(m.size() == 2);
    CHECK_THAT(area(m[0].ends), WithinAbs(0.6, measure_tolerance));
    CHECK_THAT(area(m[1].ends), WithinAbs(0.6, measure_tolerance));
    CHECK_THAT(area(m[0].face_b), WithinAbs(12.0, measure_tolerance));
}

TEST_CASE("walls: a wall ending against the middle of another is not joined", "[geom][walls]") {
    // The stem from (0, 0) to (0, 3) starts on the centre line of the wall from (-3, 0) to (3, 0),
    // not at an end: both have square ends and full faces.
    const Wall bar = wall_from({-3.0, 0.0}, {3.0, 0.0});
    const Wall stem = wall_from({0.0, 0.0}, {0.0, 3.0});
    const std::vector<WallMesh> m = build_all({bar, stem});
    REQUIRE(m.size() == 2);
    check_wall(m[0], bar);
    check_wall(m[1], stem);
    CHECK_THAT(area(m[0].face_a), WithinAbs(18.0, measure_tolerance));
    CHECK_THAT(area(m[0].face_b), WithinAbs(18.0, measure_tolerance));
    CHECK_THAT(area(m[1].face_a), WithinAbs(9.0, measure_tolerance));
    CHECK_THAT(area(m[1].ends), WithinAbs(0.6, measure_tolerance));
}

TEST_CASE("walls: two walls nearly in line with different thicknesses are joined square, not "
          "with a far spike",
          "[geom][walls][accuracy]") {
    // The second wall turns by 1e-8 rad: far above parallel_sine, but its 0.2 m thickness against
    // the first's 0.1 m would put a mitre corner ~5e6 m away. The mitre limit joins them with a
    // step instead, so each wall stays within a metre of its own centre line.
    const Wall w1 = wall_from({0.0, 0.0}, {4.0, 0.0}, height_m, 0.1);
    const Wall w2 = wall_from({4.0, 0.0}, {8.0, 4e-8}, height_m, 0.2);
    const std::vector<WallMesh> m = build_all({w1, w2});
    REQUIRE(m.size() == 2);
    for (const WallMesh& wall : m) {
        const Mesh all = whole(wall);
        CHECK(is_closed(all));
        for (const dvec3& p : all.positions) {
            CHECK(std::abs(p.y) < 1.0);
            CHECK(p.x > -1.0);
            CHECK(p.x < 9.0);
        }
    }
    // Square ends, so each wall's volume is its length times its thickness times the height:
    // sums of ~100 metre-sized products, rounding ~1e-14; 1e-9 as the criterion's.
    CHECK_THAT(volume(whole(m[0])), WithinAbs(4.0 * 0.1 * height_m, measure_tolerance));
    CHECK_THAT(volume(whole(m[1])), WithinAbs(4.0 * 0.2 * height_m, measure_tolerance));
}

TEST_CASE("walls: two walls meeting at too sharp an angle are both rejected", "[geom][walls]") {
    // 1 degree between them: a mitre would reach (t/2)/sin(0.5 deg) = 5.7 m from the joint.
    const double angle = pi / 180.0;
    const Wall w1 = wall_from({0.0, 0.0}, {6.0, 0.0});
    const Wall w2 = wall_from({0.0, 0.0}, {6.0 * std::cos(angle), 6.0 * std::sin(angle)});
    const std::vector<BuiltWall> built = wall_meshes(std::vector{w1, w2});
    REQUIRE(built.size() == 2);
    for (const BuiltWall& b : built) {
        CHECK_FALSE(b.mesh.has_value());
        CHECK_THAT(b.problem, Catch::Matchers::ContainsSubstring("sharp"));
    }
}

TEST_CASE("walls: a wall with more than max_openings_per_wall openings is rejected",
          "[geom][walls]") {
    std::vector<Opening> many;
    Wall long_wall = wall_from({0.0, 0.0}, {10000.0, 0.0});
    for (std::size_t i = 0; i <= max_openings_per_wall; ++i) {
        many.push_back(Opening{.offset_m = 1.0 + 5.0 * static_cast<double>(i),
                               .width_m = 1.0,
                               .sill_m = 0.0,
                               .height_m = 2.0});
    }
    long_wall.openings = many;
    CHECK_THROWS_AS(wall_mesh(long_wall), std::invalid_argument);
    long_wall.openings.pop_back();
    CHECK_NOTHROW(wall_mesh(long_wall));
}

TEST_CASE("walls: an opening whose top rounds to just below the wall's top reaches it",
          "[geom][walls]") {
    // A top 1e-12 m below the wall's would leave a sliver of wall above the opening; it is taken
    // as reaching the top, so the top is cut, there is no head, and the mesh stays closed.
    Wall w = straight_wall(
        {Opening{.offset_m = 1.5, .width_m = 1.0, .sill_m = 0.0, .height_m = height_m - 1e-12}});
    const WallMesh m = wall_mesh(w);
    CHECK(is_closed(whole(m)));
    // Top 0.4 m^2 less the opening's 0.1 m^2; reveals are only the two full-height jambs:
    // sums of a few metre-sized products, rounding ~1e-15.
    CHECK_THAT(area(m.top), WithinAbs(0.3, measure_tolerance));
    CHECK_THAT(area(m.reveals), WithinAbs(2.0 * height_m * thickness_m, measure_tolerance));
}

TEST_CASE("walls: an opening whose top rounds to just above the wall's top reaches it",
          "[geom][walls]") {
    // Sill 10 cm and height 220 cm on a 230 cm wall: 0.1 + 2.2 is 2.3000000000000003 in doubles,
    // one ulp above 2.3. It reaches the top, as the curator meant: built, the top cut, closed.
    const Wall w =
        wall_from({0.0, 0.0}, {length_m, 0.0}, 2.3, thickness_m,
                  {Opening{.offset_m = 1.5, .width_m = 1.0, .sill_m = 0.1, .height_m = 2.2}});
    REQUIRE(0.1 + 2.2 > 2.3);
    const WallMesh m = wall_mesh(w);
    check_wall(m, w);
    // Top 4 x 0.1 less the opening's 1 x 0.1; reveals two jambs 2.2 x 0.1 and a sill 1 x 0.1:
    // sums of a few metre-sized products, rounding ~1e-15; 1e-9 as the criterion's.
    CHECK_THAT(area(m.top), WithinAbs(0.3, measure_tolerance));
    CHECK_THAT(area(m.reveals), WithinAbs(2.0 * 2.2 * 0.1 + 0.1, measure_tolerance));
}

TEST_CASE("walls: an opening narrower or lower than min_opening_m is rejected", "[geom][walls]") {
    // A millimetre is the least: a sliver of opening would make sliver faces.
    const auto with = [](double width, double sill, double height) {
        return straight_wall(
            {Opening{.offset_m = 1.5, .width_m = width, .sill_m = sill, .height_m = height}});
    };
    CHECK_THROWS_AS(wall_mesh(with(0.5e-3, 0.0, 2.1)), std::invalid_argument);
    CHECK_THROWS_AS(wall_mesh(with(1.0, 0.9, 0.5e-3)), std::invalid_argument);
    // A 1e-10 m opening just under the top, whose top snaps to the wall's.
    CHECK_THROWS_AS(wall_mesh(with(1.0, height_m - 1e-10, 1e-10)), std::invalid_argument);
    CHECK_NOTHROW(wall_mesh(with(min_opening_m, 0.9, min_opening_m)));
}

TEST_CASE("walls: two walls nearly in line join on one line through the joint, with no gap",
          "[geom][walls][accuracy]") {
    // 0.1 and 0.5 m thick, 179.9 degrees apart: their mitre corner would be 0.2 / sin(0.1 deg),
    // ~115 m away, past the mitre limit, so both end on one line through the joint, square to the
    // mean of their directions. Each end is cut through its centre line's end, so each wall's
    // plan is its length times its thickness, and together they fill the joint once.
    const double turn_rad = 0.1 * pi / 180.0;
    const dvec2 joint{4.0, 0.0};
    const dvec2 far_end = joint + 4.0 * dvec2(std::cos(turn_rad), std::sin(turn_rad));
    const Wall w1 = wall_from({0.0, 0.0}, joint, height_m, 0.1);
    const Wall w2 = wall_from(joint, far_end, height_m, 0.5);
    const std::vector<WallMesh> m = build_all({w1, w2});
    REQUIRE(m.size() == 2);
    // Sums of ~100 metre-sized products, rounding ~1e-14; 1e-9 as the criterion's.
    CHECK_THAT(volume(whole(m[0])), WithinAbs(4.0 * 0.1 * height_m, measure_tolerance));
    CHECK_THAT(volume(whole(m[1])), WithinAbs(4.0 * 0.5 * height_m, measure_tolerance));

    // Every point of both walls' ends at the joint lies on one line through it: the cross
    // product of their offsets from the joint with that line's direction is zero, to rounding of
    // metre-sized values (1e-12).
    const dvec2 mean = glm::normalize(dvec2(-1.0, 0.0) - (far_end - joint) / 4.0);
    const dvec2 across{-mean.y, mean.x};
    std::size_t off_line = 0;
    for (const WallMesh& wall : m) {
        for (const dvec3& p : wall.ends.positions) {
            const dvec2 offset = dvec2(p) - joint;
            if (glm::length(offset) < 1.0) {
                off_line += std::abs(offset.x * across.y - offset.y * across.x) > 1e-12 ? 1 : 0;
            }
        }
    }
    CHECK(off_line == 0);
}
