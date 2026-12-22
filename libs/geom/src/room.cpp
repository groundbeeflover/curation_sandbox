// SPDX-License-Identifier: Apache-2.0

#include <cs/geom/room.hpp>

#include <cs/geom/wall_face.hpp>

#include "build.hpp"

#include <glm/geometric.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <numeric>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace cs::geom {

namespace {

double cross(glm::dvec2 a, glm::dvec2 b) {
    return a.x * b.y - a.y * b.x;
}

// Positive when a, b, c turn anticlockwise, 0 when they are in line.
double turn(glm::dvec2 a, glm::dvec2 b, glm::dvec2 c) {
    return cross(b - a, c - a);
}

// Whether p, in line with a and b, lies on the segment between them.
bool within(glm::dvec2 a, glm::dvec2 b, glm::dvec2 p) {
    return std::min(a.x, b.x) <= p.x && p.x <= std::max(a.x, b.x) && std::min(a.y, b.y) <= p.y &&
           p.y <= std::max(a.y, b.y);
}

// Whether the segments ab and cd cross or touch.
bool segments_meet(glm::dvec2 a, glm::dvec2 b, glm::dvec2 c, glm::dvec2 d) {
    // Apart in x or y: settled without turns, whose signs are rounding noise for segments nearly
    // on one line, as neighbouring sides through points in line with each other are.
    if (std::max(a.x, b.x) < std::min(c.x, d.x) || std::max(c.x, d.x) < std::min(a.x, b.x) ||
        std::max(a.y, b.y) < std::min(c.y, d.y) || std::max(c.y, d.y) < std::min(a.y, b.y)) {
        return false;
    }
    const double c_side = turn(a, b, c);
    const double d_side = turn(a, b, d);
    const double a_side = turn(c, d, a);
    const double b_side = turn(c, d, b);
    if (((c_side > 0.0 && d_side < 0.0) || (c_side < 0.0 && d_side > 0.0)) &&
        ((a_side > 0.0 && b_side < 0.0) || (a_side < 0.0 && b_side > 0.0))) {
        return true;
    }
    return (c_side == 0.0 && within(a, b, c)) || (d_side == 0.0 && within(a, b, d)) ||
           (a_side == 0.0 && within(c, d, a)) || (b_side == 0.0 && within(c, d, b));
}

// A point within this distance of the line between its neighbours, and between them, is in line
// with them: far below anything a curator draws, and far above the rounding of a point computed
// along a side (about 1e-13 m a kilometre from the origin).
constexpr double in_line_m = 1e-9;

bool in_line(glm::dvec2 before, glm::dvec2 p, glm::dvec2 after) {
    const glm::dvec2 side = after - before;
    const double length_squared = glm::dot(side, side);
    const double along = glm::dot(p - before, side);
    // turn() is the distance from the line times the side's length.
    return along > 0.0 && along < length_squared &&
           std::abs(turn(before, p, after)) <= in_line_m * std::sqrt(length_squared);
}

[[noreturn]] void reject_outline(const char* function, const std::string& why) {
    throw std::invalid_argument(std::string("geom::") + function + ": the outline " + why);
}

// Throws unless the outline has an allowed number of points, each finite and unlike the next.
// Returns twice its signed area: positive when it runs anticlockwise.
double check_outline(std::span<const glm::dvec2> outline, const char* function) {
    if (outline.size() < 3 || outline.size() > max_outline_points) {
        reject_outline(function, "must have 3 to " + std::to_string(max_outline_points) +
                                     " points, not " + std::to_string(outline.size()));
    }
    for (const glm::dvec2 p : outline) {
        detail::require_finite(p.x, function, "an outline point's x");
        detail::require_finite(p.y, function, "an outline point's y");
    }
    // The shoelace formula, from the first point, which keeps the terms small far from the origin.
    double twice_area = 0.0;
    for (std::size_t i = 0; i < outline.size(); ++i) {
        const glm::dvec2 next = outline[(i + 1) % outline.size()];
        if (outline[i] == next) {
            reject_outline(function, "repeats point " + std::to_string(i));
        }
        twice_area += cross(outline[i] - outline[0], next - outline[0]);
    }
    if (!std::isfinite(twice_area)) {
        reject_outline(function, "is too large");
    }
    if (twice_area == 0.0) {
        reject_outline(function, "encloses no area");
    }
    return twice_area;
}

// Throws unless no two sides cross or touch, other than neighbours at their shared point, and no
// side doubles back along the one before it.
void require_simple(std::span<const glm::dvec2> outline, const char* function) {
    const std::size_t n = outline.size();
    const auto point = [&](std::size_t i) { return outline[i % n]; };
    for (std::size_t i = 0; i < n; ++i) {
        const glm::dvec2 before = point(i + n - 1);
        if (turn(before, point(i), point(i + 1)) == 0.0 &&
            glm::dot(before - point(i), point(i + 1) - point(i)) > 0.0) {
            reject_outline(function, "doubles back at point " + std::to_string(i));
        }
        // Side i runs from point i to point i + 1; its neighbours are sides i - 1 and i + 1.
        for (std::size_t j = i + 2; j < n; ++j) {
            if (i == 0 && j == n - 1) {
                continue;
            }
            if (segments_meet(point(i), point(i + 1), point(j), point(j + 1))) {
                reject_outline(function, "is not simple: side " + std::to_string(i) +
                                             " meets side " + std::to_string(j));
            }
        }
    }
}

// A face of a room: the outline's points at height z_m, with the given triangles, facing up or
// down, with UVs (x, y) facing up and (x, -y) facing down.
Mesh outline_face(std::span<const glm::dvec2> outline, double z_m,
                  std::vector<std::uint32_t> triangles, bool facing_up) {
    const double flip = facing_up ? 1.0 : -1.0;
    Mesh mesh;
    for (const glm::dvec2 p : outline) {
        mesh.positions.emplace_back(p, z_m);
        mesh.normals.emplace_back(0.0, 0.0, flip);
        mesh.uvs.emplace_back(p.x, flip * p.y);
    }
    mesh.indices = std::move(triangles);
    if (!facing_up) {
        for (std::size_t t = 0; t < mesh.indices.size(); t += 3) {
            std::swap(mesh.indices[t + 1], mesh.indices[t + 2]);
        }
    }
    return mesh;
}

} // namespace

Mesh room_mesh(double width_m, double depth_m, double height_m) {
    constexpr const char* function = "room_mesh";
    detail::require_positive(width_m, function, "the width");
    detail::require_positive(depth_m, function, "the depth");
    detail::require_positive(height_m, function, "the height");

    // Every corner is built from these values alone, so faces share corners bit for bit.
    const double w = width_m;
    const double d = depth_m;
    const double h = height_m;
    const std::array<glm::dvec2, 4> outline{{{0.0, 0.0}, {w, 0.0}, {w, d}, {0.0, d}}};

    Mesh mesh;
    // The floor faces up; seen from above the outline runs anticlockwise.
    detail::add_planar_quad(
        mesh, {{{outline[0], 0.0}, {outline[1], 0.0}, {outline[2], 0.0}, {outline[3], 0.0}}},
        {1.0, 0.0, 0.0}, {0.0, 1.0, 0.0}, {outline[0], 0.0});
    // The ceiling faces down, so seen from below it runs the other way, and v runs along -y.
    detail::add_planar_quad(mesh,
                            {{{outline[0], h}, {outline[3], h}, {outline[2], h}, {outline[1], h}}},
                            {1.0, 0.0, 0.0}, {0.0, -1.0, 0.0}, {outline[3], h});
    // Each wall is face A of a wall along its side of the outline, whose inside is on the left.
    for (std::size_t i = 0; i < outline.size(); ++i) {
        const glm::dvec2 start = outline[i];
        const glm::dvec2 end = outline[(i + 1) % outline.size()];
        const FaceFrame face = wall_face_frame(start, end, 0.0, WallFace::a);
        // Seen from inside: the face's left end (the side's end) at the bottom left, anticlockwise.
        detail::add_planar_quad(mesh, {{{end, 0.0}, {start, 0.0}, {start, h}, {end, h}}}, face.u,
                                face.v, face.origin);
    }
    return mesh;
}

std::vector<std::uint32_t> triangulate_outline(std::span<const glm::dvec2> outline_m) {
    constexpr const char* function = "triangulate_outline";
    const double twice_area = check_outline(outline_m, function);
    require_simple(outline_m, function);

    const std::size_t n = outline_m.size();
    std::vector<std::uint32_t> ring(n); // the outline anticlockwise, as indices
    std::iota(ring.begin(), ring.end(), 0u);
    if (twice_area < 0.0) {
        std::ranges::reverse(ring);
    }
    const auto at = [&](std::uint32_t index) { return outline_m[index]; };

    // Set aside the points in line with their neighbours: whether such a point turns left or right
    // is rounding, which would make it a sliver ear or block every ear near it. They go back in
    // below, on the sides they lie on.
    const std::vector<std::uint32_t> order = ring;
    for (bool removed = true; removed && ring.size() > 3;) {
        removed = false;
        for (std::size_t i = 0; i < ring.size() && ring.size() > 3;) {
            const std::size_t m = ring.size();
            if (in_line(at(ring[(i + m - 1) % m]), at(ring[i]), at(ring[(i + 1) % m]))) {
                ring.erase(ring.begin() + static_cast<std::ptrdiff_t>(i));
                removed = true;
            } else {
                ++i;
            }
        }
    }
    // For each point kept, the next one kept, and the points set aside between them.
    std::vector<std::uint32_t> next_kept(n, static_cast<std::uint32_t>(n));
    std::vector<std::vector<std::uint32_t>> between(n);
    {
        std::size_t k =
            static_cast<std::size_t>(std::ranges::find(order, ring.front()) - order.begin());
        for (std::size_t kept = 0; kept < ring.size(); ++kept) {
            const std::uint32_t from = ring[kept];
            const std::uint32_t to = ring[(kept + 1) % ring.size()];
            next_kept[from] = to;
            for (k = (k + 1) % n; order[k] != to; k = (k + 1) % n) {
                between[from].push_back(order[k]);
            }
        }
    }

    // Ear clipping: cut off a corner whose triangle turns anticlockwise and holds no other point
    // of the outline, not even on its edges, until three corners are left. A simple outline with
    // an area always has such a corner.
    const auto is_ear = [&](std::size_t i) {
        const std::size_t m = ring.size();
        const glm::dvec2 a = at(ring[(i + m - 1) % m]);
        const glm::dvec2 b = at(ring[i]);
        const glm::dvec2 c = at(ring[(i + 1) % m]);
        if (!(turn(a, b, c) > 0.0)) {
            return false;
        }
        for (std::size_t k = 0; k < m; ++k) {
            if (k == i || k == (i + 1) % m || k == (i + m - 1) % m) {
                continue;
            }
            const glm::dvec2 p = at(ring[k]);
            if (turn(a, b, p) >= 0.0 && turn(b, c, p) >= 0.0 && turn(c, a, p) >= 0.0) {
                return false;
            }
        }
        return true;
    };
    std::vector<std::array<std::uint32_t, 3>> ears;
    std::size_t i = 0;
    std::size_t misses = 0;
    while (ring.size() > 3) {
        const std::size_t m = ring.size();
        if (is_ear(i)) {
            ears.push_back({ring[(i + m - 1) % m], ring[i], ring[(i + 1) % m]});
            ring.erase(ring.begin() + static_cast<std::ptrdiff_t>(i));
            // The corner before may have become an ear.
            i = (i + m - 2) % (m - 1);
            misses = 0;
        } else if (++misses > m) {
            reject_outline(function, "is too nearly degenerate to divide into triangles");
        } else {
            i = (i + 1) % m;
        }
    }
    if (!(turn(at(ring[0]), at(ring[1]), at(ring[2])) > 0.0)) {
        reject_outline(function, "is too nearly degenerate to divide into triangles");
    }
    ears.push_back({ring[0], ring[1], ring[2]});

    // Put the points set aside back: a triangle with a side of the outline that has such points
    // on it becomes a fan from its third corner, across them.
    std::vector<std::uint32_t> triangles;
    triangles.reserve(3 * (n - 2));
    while (!ears.empty()) {
        const std::array<std::uint32_t, 3> t = ears.back();
        ears.pop_back();
        std::size_t e = 0; // the triangle's side from t[e] to t[e + 1] with points to put back
        while (e < 3 && !(next_kept[t[e]] == t[(e + 1) % 3] && !between[t[e]].empty())) {
            ++e;
        }
        if (e == 3) {
            triangles.insert(triangles.end(), t.begin(), t.end());
            continue;
        }
        const std::uint32_t apex = t[(e + 2) % 3];
        std::uint32_t previous = t[e];
        for (const std::uint32_t point : between[t[e]]) {
            ears.push_back({previous, point, apex});
            previous = point;
        }
        ears.push_back({previous, t[(e + 1) % 3], apex});
        between[t[e]].clear();
    }
    return triangles;
}

Mesh room_floor(std::span<const glm::dvec2> outline_m, double z_m) {
    detail::require_finite(z_m, "room_floor", "the floor's height");
    return outline_face(outline_m, z_m, triangulate_outline(outline_m), true);
}

Mesh room_ceiling(std::span<const glm::dvec2> outline_m, double z_m) {
    detail::require_finite(z_m, "room_ceiling", "the ceiling's height");
    return outline_face(outline_m, z_m, triangulate_outline(outline_m), false);
}

Mesh room_walls(std::span<const glm::dvec2> outline_m, double floor_z_m, double ceiling_z_m,
                std::span<const bool> leave_out) {
    constexpr const char* function = "room_walls";
    detail::require_finite(floor_z_m, function, "the floor's height");
    detail::require_finite(ceiling_z_m, function, "the ceiling's height");
    if (!(ceiling_z_m > floor_z_m)) {
        throw std::invalid_argument("geom::room_walls: the ceiling must be above the floor");
    }
    const bool anticlockwise = check_outline(outline_m, function) > 0.0;

    const std::size_t n = outline_m.size();
    if (!leave_out.empty() && leave_out.size() != n) {
        throw std::invalid_argument(
            "geom::room_walls: leave_out must have one flag for each side of the outline");
    }
    Mesh mesh;
    for (std::size_t i = 0; i < n; ++i) {
        if (!leave_out.empty() && leave_out[i]) {
            continue;
        }
        // Run anticlockwise, so that the room is on each side's left, where face A is.
        glm::dvec2 start = outline_m[i];
        glm::dvec2 end = outline_m[(i + 1) % n];
        if (!anticlockwise) {
            std::swap(start, end);
        }
        const FaceFrame face = wall_face_frame(start, end, 0.0, WallFace::a);
        // Corners straight from the outline, so that neighbouring sides, the floor and the
        // ceiling share them bit for bit.
        detail::add_planar_quad(
            mesh,
            {{{end, floor_z_m}, {start, floor_z_m}, {start, ceiling_z_m}, {end, ceiling_z_m}}},
            face.u, face.v, face.origin);
    }
    return mesh;
}

} // namespace cs::geom
