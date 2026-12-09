// SPDX-License-Identifier: Apache-2.0

#include <cs/geom/room.hpp>

#include <cs/geom/wall_face.hpp>

#include "build.hpp"

#include <glm/geometric.hpp>

#include <algorithm>
#include <array>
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

    // Ear clipping: cut off a corner whose triangle turns anticlockwise and holds no other point
    // of the outline, not even on its edges, until three corners are left. A simple outline with
    // an area always has such a corner.
    std::vector<std::uint32_t> ring(outline_m.size());
    std::iota(ring.begin(), ring.end(), 0u);
    if (twice_area < 0.0) {
        std::ranges::reverse(ring);
    }
    const auto at = [&](std::uint32_t index) { return outline_m[index]; };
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

    std::vector<std::uint32_t> triangles;
    triangles.reserve(3 * (outline_m.size() - 2));
    std::size_t i = 0;
    std::size_t misses = 0;
    while (ring.size() > 3) {
        const std::size_t m = ring.size();
        if (is_ear(i)) {
            triangles.insert(triangles.end(), {ring[(i + m - 1) % m], ring[i], ring[(i + 1) % m]});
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
    triangles.insert(triangles.end(), ring.begin(), ring.end());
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

Mesh room_walls(std::span<const glm::dvec2> outline_m, double floor_z_m, double ceiling_z_m) {
    constexpr const char* function = "room_walls";
    detail::require_finite(floor_z_m, function, "the floor's height");
    detail::require_finite(ceiling_z_m, function, "the ceiling's height");
    if (!(ceiling_z_m > floor_z_m)) {
        throw std::invalid_argument("geom::room_walls: the ceiling must be above the floor");
    }
    const bool anticlockwise = check_outline(outline_m, function) > 0.0;

    const std::size_t n = outline_m.size();
    Mesh mesh;
    for (std::size_t i = 0; i < n; ++i) {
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
