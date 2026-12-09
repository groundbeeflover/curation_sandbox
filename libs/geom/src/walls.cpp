// SPDX-License-Identifier: Apache-2.0

#include <cs/geom/walls.hpp>

#include <cs/geom/wall_face.hpp>

#include "build.hpp"

#include <glm/geometric.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <numeric>
#include <sstream>
#include <stdexcept>
#include <tuple>
#include <utility>
#include <vector>

namespace cs::geom {

namespace {

double cross(glm::dvec2 a, glm::dvec2 b) {
    return a.x * b.y - a.y * b.x;
}

glm::dvec2 left_of(glm::dvec2 direction) {
    return {-direction.y, direction.x};
}

// Two directions from a joint closer than this (the sine of the angle between them) are taken
// as parallel: 1e-9 rad is a micrometre over a kilometre, far below what a curator draws, and far
// above the rounding of a direction computed from metre-sized coordinates (~1e-16).
constexpr double parallel_sine = 1e-9;

// A joint's corner farther from the joint than this many half-thicknesses (of the thicker wall)
// is a spike: two walls meeting at less than about 2.3 degrees, or nearly in line with different
// thicknesses, where the face lines cross far away.
constexpr double mitre_limit = 50.0;

// An opening's top or sill this close to the wall's top or the floor, either side, is taken as
// reaching it, so that rounding in sill + height neither refuses an opening to the top nor leaves
// a sliver of wall.
constexpr double snap_m = 1e-9;

// A sentence for the curator, built from pieces streamed in.
template <typename... Parts> std::string sentence(const Parts&... parts) {
    std::ostringstream out;
    (out << ... << parts);
    return out.str();
}

// What wall_meshes knows of a wall that can be built: its centre line, and the corners of its
// faces at each end, in plan. A free end's corners are square; a joint moves them.
struct Plan {
    glm::dvec2 start{0.0};
    glm::dvec2 end{0.0};
    glm::dvec2 direction{0.0}; // unit, from start to end
    glm::dvec2 left{0.0};      // unit, towards face A
    double length_m = 0.0;
    double half_thickness_m = 0.0;
    glm::dvec2 a_start{0.0}, b_start{0.0}, a_end{0.0}, b_end{0.0};
};

// The problem with a wall's own values, or an empty string.
std::string check_wall(const Wall& wall) {
    const auto finite = [](glm::dvec2 p) { return std::isfinite(p.x) && std::isfinite(p.y); };
    if (!finite(wall.start_m) || !finite(wall.end_m)) {
        return "its ends must be finite";
    }
    if (wall.start_m == wall.end_m) {
        return "its start and end must differ";
    }
    const glm::dvec2 along = wall.end_m - wall.start_m;
    if (!std::isfinite(std::hypot(along.x, along.y))) {
        return "it is too long";
    }
    if (!(std::isfinite(wall.height_m) && wall.height_m > 0.0)) {
        return sentence("its height must be positive and finite, not ", wall.height_m);
    }
    if (!(std::isfinite(wall.thickness_m) && wall.thickness_m > 0.0)) {
        return sentence("its thickness must be positive and finite, not ", wall.thickness_m);
    }
    return {};
}

Plan square_plan(const Wall& wall) {
    Plan plan;
    plan.start = wall.start_m;
    plan.end = wall.end_m;
    const glm::dvec2 along = wall.end_m - wall.start_m;
    plan.length_m = std::hypot(along.x, along.y);
    plan.direction = along / plan.length_m;
    plan.left = left_of(plan.direction);
    plan.half_thickness_m = wall.thickness_m / 2.0;
    const glm::dvec2 side = plan.left * plan.half_thickness_m;
    plan.a_start = plan.start + side;
    plan.b_start = plan.start - side;
    plan.a_end = plan.end + side;
    plan.b_end = plan.end - side;
    return plan;
}

// One wall's end at a joint, looking along the wall from there.
struct Arm {
    std::size_t wall = 0;
    bool at_end = false; // the wall's end, not its start
    glm::dvec2 out{0.0}; // unit: from the joint along the wall
    double half_thickness = 0.0;
    double angle = 0.0; // of `out`, for sorting around the joint
};

// Joins the arms meeting at `point`: each arm's left face meets the right face of the next arm
// anticlockwise, at one corner they share.
void join(glm::dvec2 point, std::vector<Arm>& arms, std::vector<Plan>& plans,
          std::vector<BuiltWall>& results) {
    std::ranges::sort(arms, {}, &Arm::angle);
    // Looking out from the joint, an arm's left face is face A at the wall's start and face B
    // at its end.
    const auto set_left = [&](const Arm& arm, glm::dvec2 corner) {
        (arm.at_end ? plans[arm.wall].b_end : plans[arm.wall].a_start) = corner;
    };
    const auto set_right = [&](const Arm& arm, glm::dvec2 corner) {
        (arm.at_end ? plans[arm.wall].a_end : plans[arm.wall].b_start) = corner;
    };
    for (std::size_t k = 0; k < arms.size(); ++k) {
        const Arm& p = arms[k];
        const Arm& q = arms[(k + 1) % arms.size()];
        // Offsets from the joint to a point on p's left face and on q's right face.
        const glm::dvec2 on_p = left_of(p.out) * p.half_thickness;
        const glm::dvec2 on_q = -left_of(q.out) * q.half_thickness;
        const double sine = cross(p.out, q.out);
        const auto refuse = [&](const char* problem) {
            for (const std::size_t wall : {p.wall, q.wall}) {
                results[wall].problem = problem;
            }
        };
        // Nearly in line: both walls end on one line through the joint, square to the mean of
        // their directions, so that they meet with no gap or overlap, stepped if their
        // thicknesses differ.
        const auto step = [&] {
            const glm::dvec2 across = left_of(glm::normalize(p.out - q.out));
            // Where the face line offset + s out crosses that line; out is nearly square to it.
            const auto on_end_line = [&](glm::dvec2 offset, glm::dvec2 out) {
                return point + (offset + out * (cross(across, offset) / cross(out, across)));
            };
            const glm::dvec2 corner = on_end_line(on_p, p.out);
            set_left(p, corner);
            set_right(q, p.half_thickness == q.half_thickness ? corner : on_end_line(on_q, q.out));
        };
        const bool same_way = glm::dot(p.out, q.out) > 0.0;
        if (std::abs(sine) <= parallel_sine) {
            if (same_way) {
                refuse("it runs over another wall from the end they share");
            } else {
                step();
            }
            continue;
        }
        // Where the line on_p + s p.out crosses the line on_q + r q.out.
        const double s = cross(on_q - on_p, q.out) / sine;
        const glm::dvec2 offset = on_p + p.out * s;
        if (glm::length(offset) > mitre_limit * std::max(p.half_thickness, q.half_thickness)) {
            if (same_way) {
                refuse("it meets another wall at too sharp an angle to join them");
            } else {
                step();
            }
            continue;
        }
        const glm::dvec2 corner = point + offset;
        set_left(p, corner);
        set_right(q, corner);
    }
}

// Triangles between two chains of points, which run side by side up a flat face seen from its
// front: the left chain's points are 0 to left.size() - 1, the right chain's follow, and each
// chain's positions along its run are ascending. Anticlockwise seen from the front.
std::vector<std::uint32_t> zip(const std::vector<double>& left, const std::vector<double>& right) {
    const auto r = [&](std::size_t j) { return static_cast<std::uint32_t>(left.size() + j); };
    std::vector<std::uint32_t> triangles;
    std::uint32_t i = 0;
    std::size_t j = 0;
    while (i + 1 < left.size() || j + 1 < right.size()) {
        if (j + 1 == right.size() || (i + 1 < left.size() && left[i + 1] <= right[j + 1])) {
            triangles.insert(triangles.end(), {i, r(j), i + 1});
            ++i;
        } else {
            triangles.insert(triangles.end(), {i, r(j), r(j + 1)});
            ++j;
        }
    }
    return triangles;
}

// Adds a flat face: its points, its triangles (indices into the points), the normal
// cross(u_axis, v_axis) and UVs in metres from uv_origin.
void add_face(Mesh& mesh, const std::vector<glm::dvec3>& points,
              const std::vector<std::uint32_t>& triangles, glm::dvec3 u_axis, glm::dvec3 v_axis,
              glm::dvec3 uv_origin) {
    const auto first = static_cast<std::uint32_t>(mesh.positions.size());
    const glm::dvec3 normal = glm::cross(u_axis, v_axis);
    for (const glm::dvec3& p : points) {
        mesh.positions.push_back(p);
        mesh.normals.push_back(normal);
        mesh.uvs.emplace_back(glm::dot(p - uv_origin, u_axis), glm::dot(p - uv_origin, v_axis));
    }
    for (const std::uint32_t index : triangles) {
        mesh.indices.push_back(first + index);
    }
}

struct Hole {
    double from_m = 0.0; // along the centre line, from the start
    double to_m = 0.0;
    double sill_m = 0.0;
    double top_m = 0.0;
};

// The problem with the wall's openings, or an empty string; fills `holes`, sorted along the wall.
std::string check_openings(const Wall& wall, const Plan& plan, std::vector<Hole>& holes) {
    // An opening must lie where both faces are, and leave wall between it and each end.
    const auto along = [&](glm::dvec2 corner) {
        return glm::dot(corner - plan.start, plan.direction);
    };
    const double lowest = std::max({0.0, along(plan.a_start), along(plan.b_start)});
    const double highest = std::min({plan.length_m, along(plan.a_end), along(plan.b_end)});

    if (wall.openings.size() > max_openings_per_wall) {
        return sentence("it has ", wall.openings.size(), " openings; at most ",
                        max_openings_per_wall, " are allowed");
    }
    for (const Opening& o : wall.openings) {
        if (!std::isfinite(o.offset_m)) {
            return sentence("an opening's offset must be finite, not ", o.offset_m);
        }
        // Named by where it is, which is how a curator knows it.
        const std::string opening = sentence("the opening at ", o.offset_m, " m along the wall");
        if (!(std::isfinite(o.width_m) && o.width_m >= min_opening_m)) {
            return sentence(opening, " must be at least ", min_opening_m, " m wide, not ",
                            o.width_m);
        }
        if (!(std::isfinite(o.height_m) && o.height_m >= min_opening_m)) {
            return sentence(opening, " must be at least ", min_opening_m, " m high, not ",
                            o.height_m);
        }
        if (!(std::isfinite(o.sill_m) && o.sill_m >= 0.0)) {
            return sentence(opening, " must have a sill of at least 0, not ", o.sill_m);
        }
        if (!(o.offset_m > lowest && o.offset_m + o.width_m < highest)) {
            return sentence(opening, " (to ", o.offset_m + o.width_m, " m) must lie between ",
                            lowest, " and ", highest,
                            " m, where both faces are, clear of the wall's ends and joints");
        }
        // A top within snap_m of the wall's, above or below, reaches it: sill + height may round
        // either way.
        const double top_m = o.sill_m + o.height_m;
        if (!(top_m <= wall.height_m + snap_m)) {
            return sentence(opening, " reaches ", top_m, " m, above the wall's top at ",
                            wall.height_m, " m");
        }
        holes.push_back({o.offset_m, o.offset_m + o.width_m, o.sill_m <= snap_m ? 0.0 : o.sill_m,
                         std::abs(top_m - wall.height_m) <= snap_m ? wall.height_m : top_m});
    }
    std::ranges::sort(holes, {}, &Hole::from_m);
    for (std::size_t k = 1; k < holes.size(); ++k) {
        if (!(holes[k - 1].to_m < holes[k].from_m)) {
            return sentence("the openings at ", holes[k - 1].from_m, " and ", holes[k].from_m,
                            " m along the wall overlap or touch");
        }
    }
    return {};
}

WallMesh build(const Wall& wall, const Plan& plan, const std::vector<Hole>& holes) {
    const double h = wall.height_m;
    const glm::dvec3 up{0.0, 0.0, 1.0};
    const glm::dvec3 world_origin{0.0};
    const glm::dvec3 along{plan.direction, 0.0};
    const glm::dvec3 left{plan.left, 0.0};

    // The faces' points in plan, from start to end: the corners at the ends, and both sides of
    // each hole in between. Point 1 + 2k is the near side of hole k, point 2 + 2k its far side.
    const std::size_t m = 2 + 2 * holes.size();
    std::vector<glm::dvec2> rail_a{plan.a_start};
    std::vector<glm::dvec2> rail_b{plan.b_start};
    for (const Hole& hole : holes) {
        for (const double x : {hole.from_m, hole.to_m}) {
            const glm::dvec2 centre = plan.start + plan.direction * x;
            rail_a.push_back(centre + plan.left * plan.half_thickness_m);
            rail_b.push_back(centre - plan.left * plan.half_thickness_m);
        }
    }
    rail_a.push_back(plan.a_end);
    rail_b.push_back(plan.b_end);

    // The heights at which a face has corners above point i: the bottom and top, and a hole's
    // sill and top at its sides.
    const auto heights = [&](std::size_t i) {
        std::vector<double> z{0.0};
        if (i != 0 && i != m - 1) {
            const Hole& hole = holes[(i - 1) / 2];
            if (hole.sill_m > 0.0) {
                z.push_back(hole.sill_m);
            }
            if (hole.top_m < h) {
                z.push_back(hole.top_m);
            }
        }
        z.push_back(h);
        return z;
    };
    const auto is_hole = [&](std::size_t column) { return column % 2 == 1 && column + 1 < m; };

    WallMesh result;

    // Faces A and B, column by column between neighbouring points: a solid column from bottom to
    // top, a hole's column below its sill and above its top.
    for (const WallFace side : {WallFace::a, WallFace::b}) {
        const bool a = side == WallFace::a;
        const std::vector<glm::dvec2>& rail = a ? rail_a : rail_b;
        const FaceFrame frame = wall_face_frame(plan.start, plan.end, wall.thickness_m, side);
        Mesh& mesh = a ? result.face_a : result.face_b;
        // The column between point c and the next, with corners at these heights above each.
        const auto add_column = [&](std::size_t c, const std::vector<double>& near_z,
                                    const std::vector<double>& far_z) {
            // Seen from the front, face B runs from the wall's start on the left, face A from its
            // end.
            const glm::dvec2 left_point = rail[a ? c + 1 : c];
            const glm::dvec2 right_point = rail[a ? c : c + 1];
            const std::vector<double>& left_z = a ? far_z : near_z;
            const std::vector<double>& right_z = a ? near_z : far_z;
            std::vector<glm::dvec3> points;
            for (const double z : left_z) {
                points.emplace_back(left_point, z);
            }
            for (const double z : right_z) {
                points.emplace_back(right_point, z);
            }
            add_face(mesh, points, zip(left_z, right_z), frame.u, frame.v, frame.origin);
        };
        for (std::size_t c = 0; c + 1 < m; ++c) {
            if (!is_hole(c)) {
                add_column(c, heights(c), heights(c + 1));
                continue;
            }
            const Hole& hole = holes[c / 2];
            if (hole.sill_m > 0.0) {
                add_column(c, {0.0, hole.sill_m}, {0.0, hole.sill_m});
            }
            if (hole.top_m < h) {
                add_column(c, {hole.top_m, h}, {hole.top_m, h});
            }
        }
    }

    // The reveals: each hole's sides, facing into it, and its sill and head.
    for (std::size_t k = 0; k < holes.size(); ++k) {
        const Hole& hole = holes[k];
        const std::size_t near = 1 + 2 * k;
        const std::size_t far = near + 1;
        const auto at = [](glm::dvec2 p, double z) { return glm::dvec3(p, z); };
        detail::add_planar_quad(result.reveals,
                                {{at(rail_b[near], hole.sill_m), at(rail_a[near], hole.sill_m),
                                  at(rail_a[near], hole.top_m), at(rail_b[near], hole.top_m)}},
                                left, up, world_origin);
        detail::add_planar_quad(result.reveals,
                                {{at(rail_a[far], hole.sill_m), at(rail_b[far], hole.sill_m),
                                  at(rail_b[far], hole.top_m), at(rail_a[far], hole.top_m)}},
                                -left, up, world_origin);
        if (hole.sill_m > 0.0) {
            detail::add_planar_quad(result.reveals,
                                    {{at(rail_b[near], hole.sill_m), at(rail_b[far], hole.sill_m),
                                      at(rail_a[far], hole.sill_m), at(rail_a[near], hole.sill_m)}},
                                    along, left, world_origin);
        }
        if (hole.top_m < h) {
            detail::add_planar_quad(result.reveals,
                                    {{at(rail_a[near], hole.top_m), at(rail_a[far], hole.top_m),
                                      at(rail_b[far], hole.top_m), at(rail_b[near], hole.top_m)}},
                                    along, -left, world_origin);
        }
    }

    // The ends: from one face's corner to the centre line's end and on to the other face's, so
    // that a joint's neighbours share the same two quads, facing the other way.
    const auto add_end = [&](glm::dvec2 from, glm::dvec2 through, glm::dvec2 to) {
        for (const auto& [p, q] : {std::pair{from, through}, {through, to}}) {
            detail::add_planar_quad(result.ends, {{{p, 0.0}, {q, 0.0}, {q, h}, {p, h}}},
                                    glm::dvec3(glm::normalize(q - p), 0.0), up, world_origin);
        }
    };
    add_end(plan.a_start, plan.start, plan.b_start);
    add_end(plan.b_end, plan.end, plan.a_end);

    // The top and bottom, in pieces between the holes that cut them. Each piece runs anticlockwise
    // seen from above; a piece with an end of the wall is a fan from the centre line's end, which
    // sees all of it, and a piece between two holes is zipped from face A's side to face B's.
    const auto add_cap = [&](Mesh& mesh, double z, bool facing_up, const auto& cut_by_hole) {
        const auto add = [&](std::vector<glm::dvec2> plan_points,
                             std::vector<std::uint32_t> triangles) {
            std::vector<glm::dvec3> points;
            for (const glm::dvec2 p : plan_points) {
                points.emplace_back(p, z);
            }
            if (!facing_up) {
                for (std::size_t t = 0; t < triangles.size(); t += 3) {
                    std::swap(triangles[t + 1], triangles[t + 2]);
                }
            }
            add_face(mesh, points, triangles, along, facing_up ? left : -left, world_origin);
        };
        const auto fan = [](std::size_t count) {
            std::vector<std::uint32_t> triangles;
            for (std::uint32_t k = 1; k + 1 < count; ++k) {
                triangles.insert(triangles.end(), {0u, k, k + 1});
            }
            return triangles;
        };
        std::size_t from = 0;
        for (std::size_t k = 0; k <= holes.size(); ++k) {
            const bool last = k == holes.size();
            if (!last && !cut_by_hole(holes[k])) {
                continue;
            }
            const std::size_t to = last ? m - 1 : 1 + 2 * k; // the piece's points: from..to
            std::vector<glm::dvec2> points;
            if (from == 0 || last) {
                // Anticlockwise from a centre line's end: along face B, past the far end, back
                // along face A.
                const bool from_start = from == 0;
                points.push_back(from_start ? plan.start : plan.end);
                if (from_start) {
                    points.insert(points.end(), rail_b.begin() + from, rail_b.begin() + to + 1);
                    if (last) {
                        points.push_back(plan.end);
                    }
                    points.insert(points.end(), rail_a.rbegin() + (m - 1 - to),
                                  rail_a.rend() - from);
                } else {
                    points.insert(points.end(), rail_a.rbegin() + (m - 1 - to),
                                  rail_a.rend() - from);
                    points.insert(points.end(), rail_b.begin() + from, rail_b.begin() + to + 1);
                }
                add(points, fan(points.size()));
            } else {
                // The two sides have a point at each hole's sides: zip them pair by pair.
                std::vector<double> pairs(to - from + 1);
                std::iota(pairs.begin(), pairs.end(), 0.0);
                points.insert(points.end(), rail_a.begin() + from, rail_a.begin() + to + 1);
                points.insert(points.end(), rail_b.begin() + from, rail_b.begin() + to + 1);
                add(points, zip(pairs, pairs));
            }
            from = to + 1;
        }
    };
    add_cap(result.top, h, true, [&](const Hole& hole) { return hole.top_m == h; });
    add_cap(result.bottom, 0.0, false, [](const Hole& hole) { return hole.sill_m == 0.0; });
    return result;
}

} // namespace

Mesh whole(const WallMesh& wall) {
    Mesh mesh;
    for (const Mesh* part :
         {&wall.face_a, &wall.face_b, &wall.reveals, &wall.ends, &wall.top, &wall.bottom}) {
        append(mesh, *part);
    }
    return mesh;
}

std::vector<BuiltWall> wall_meshes(std::span<const Wall> walls) {
    std::vector<BuiltWall> results(walls.size());
    std::vector<Plan> plans(walls.size());
    std::vector<std::size_t> valid;
    for (std::size_t i = 0; i < walls.size(); ++i) {
        results[i].problem = check_wall(walls[i]);
        if (results[i].problem.empty()) {
            plans[i] = square_plan(walls[i]);
            valid.push_back(i);
        }
    }

    // The joints: the points where the ends of two or more walls are equal.
    struct EndPoint {
        glm::dvec2 point;
        Arm arm;
    };
    std::vector<EndPoint> ends;
    for (const std::size_t i : valid) {
        const Plan& plan = plans[i];
        for (const bool at_end : {false, true}) {
            const glm::dvec2 out = at_end ? -plan.direction : plan.direction;
            ends.push_back({at_end ? plan.end : plan.start,
                            {i, at_end, out, plan.half_thickness_m, std::atan2(out.y, out.x)}});
        }
    }
    std::ranges::sort(ends, {}, [](const EndPoint& e) { return std::tuple(e.point.x, e.point.y); });
    for (std::size_t first = 0; first < ends.size();) {
        std::size_t last = first + 1;
        while (last < ends.size() && ends[last].point == ends[first].point) {
            ++last;
        }
        if (last - first >= 2) {
            std::vector<Arm> arms;
            for (std::size_t k = first; k < last; ++k) {
                arms.push_back(ends[k].arm);
            }
            join(ends[first].point, arms, plans, results);
        }
        first = last;
    }

    for (const std::size_t i : valid) {
        BuiltWall& result = results[i];
        if (!result.problem.empty()) {
            continue;
        }
        const Plan& plan = plans[i];
        const auto along = [&](glm::dvec2 corner) {
            return glm::dot(corner - plan.start, plan.direction);
        };
        if (!(along(plan.a_end) > along(plan.a_start) && along(plan.b_end) > along(plan.b_start))) {
            result.problem = "it is too short for the angles of its joints: a face would have no "
                             "length";
            continue;
        }
        std::vector<Hole> holes;
        result.problem = check_openings(walls[i], plan, holes);
        if (!result.problem.empty()) {
            continue;
        }
        try {
            WallMesh mesh = build(walls[i], plan, holes);
            for (const Mesh* part :
                 {&mesh.face_a, &mesh.face_b, &mesh.reveals, &mesh.ends, &mesh.top, &mesh.bottom}) {
                detail::require_finite_positions(*part, "wall_meshes");
            }
            result.mesh = std::move(mesh);
        } catch (const std::exception& error) {
            result.problem = error.what();
        }
    }
    return results;
}

WallMesh wall_mesh(const Wall& wall) {
    std::vector<BuiltWall> built = wall_meshes(std::span(&wall, 1));
    if (!built.front().mesh) {
        throw std::invalid_argument("geom::wall_mesh: " + built.front().problem);
    }
    return std::move(*built.front().mesh);
}

} // namespace cs::geom
