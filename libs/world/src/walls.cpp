// SPDX-License-Identifier: Apache-2.0

#include "walls.hpp"

#include <cs/world/compile.hpp>

#include <cs/geom/room.hpp>
#include <cs/geom/wall_face.hpp>

#include <glm/geometric.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <utility>

namespace cs::world::detail {

std::array<FaceInPlan, 2> faces_in_plan(const geom::Wall& wall, const geom::WallMesh& mesh) {
    const auto in_plan = [&](geom::WallFace which, const geom::Mesh& face_mesh) {
        const geom::FaceFrame frame =
            geom::wall_face_frame(wall.start_m, wall.end_m, wall.thickness_m, which);
        FaceInPlan face{glm::dvec2(frame.origin), glm::dvec2(frame.u), glm::dvec2(frame.normal)};
        face.height_m = wall.height_m;
        face.centre_m = 0.5 * wall.thickness_m;
        const double start_u = glm::dot(wall.start_m - face.origin_m, face.u);
        const double end_u = glm::dot(wall.end_m - face.origin_m, face.u);
        face.centre_from_m = std::min(start_u, end_u);
        face.centre_to_m = std::max(start_u, end_u);
        // The face's UVs are the frame's (u, v) (walls.hpp), so u says how far along it reaches.
        if (!face_mesh.uvs.empty()) {
            const auto [least, greatest] =
                std::ranges::minmax(face_mesh.uvs, {}, [](const glm::dvec2& uv) { return uv.x; });
            face.from_m = least.x;
            face.to_m = greatest.x;
        }
        return face;
    };
    return {in_plan(geom::WallFace::a, mesh.face_a), in_plan(geom::WallFace::b, mesh.face_b)};
}

namespace {

// Whether the point is inside the outline, by the even-odd rule.
bool inside(std::span<const glm::dvec2> outline_m, glm::dvec2 p_m) {
    bool in = false;
    for (std::size_t i = 0, j = outline_m.size() - 1; i < outline_m.size(); j = i++) {
        const glm::dvec2 a = outline_m[i];
        const glm::dvec2 b = outline_m[j];
        if ((a.y > p_m.y) != (b.y > p_m.y) &&
            p_m.x < a.x + (p_m.y - a.y) * (b.x - a.x) / (b.y - a.y)) {
            in = !in;
        }
    }
    return in;
}

// Whether the point lies on the outline, within on_face_tolerance_m of one of its sides.
bool on_outline(std::span<const glm::dvec2> outline_m, glm::dvec2 p_m) {
    for (std::size_t i = 0, j = outline_m.size() - 1; i < outline_m.size(); j = i++) {
        const glm::dvec2 a = outline_m[j];
        const glm::dvec2 ab = outline_m[i] - a;
        const double length2 = glm::dot(ab, ab);
        const double t =
            length2 > 0.0 ? std::clamp(glm::dot(p_m - a, ab) / length2, 0.0, 1.0) : 0.0;
        if (glm::distance(p_m, a + ab * t) <= on_face_tolerance_m) {
            return true;
        }
    }
    return false;
}

} // namespace

geom::Mesh thresholds(const geom::Wall& wall, std::span<const std::vector<glm::dvec2>> floors) {
    geom::Mesh mesh;
    const glm::dvec2 along = glm::normalize(wall.end_m - wall.start_m);
    const glm::dvec2 half_across = glm::dvec2(-along.y, along.x) * (0.5 * wall.thickness_m);
    for (const geom::Opening& opening : wall.openings) {
        if (!(opening.sill_m <= 1e-9)) {
            continue;
        }
        const glm::dvec2 near = wall.start_m + along * opening.offset_m;
        const glm::dvec2 far = near + along * opening.width_m;
        const glm::dvec2 middle = 0.5 * (near + far);
        if (std::ranges::any_of(floors, [&](const auto& floor) {
                return !floor.empty() && (inside(floor, middle) || on_outline(floor, middle));
            })) {
            continue;
        }
        // Anticlockwise seen from above: along the wall on face B's side, back on face A's.
        const auto first = static_cast<std::uint32_t>(mesh.positions.size());
        for (const glm::dvec2 corner :
             {near - half_across, far - half_across, far + half_across, near + half_across}) {
            mesh.positions.emplace_back(corner, 0.0);
            mesh.normals.emplace_back(0.0, 0.0, 1.0);
            mesh.uvs.push_back(corner);
        }
        mesh.indices.insert(mesh.indices.end(),
                            {first, first + 1, first + 2, first, first + 2, first + 3});
    }
    return mesh;
}

namespace {

// The stretches of a side, as distances from its start, that faces stand for (as room_sides
// says), merged and in order; and whether the side lies along a face or centre line at all.
struct SideOnWalls {
    std::vector<std::pair<double, double>> stretches;
    bool along_a_wall = false;
};

SideOnWalls stretches_on_faces(std::span<const FaceInPlan> faces, glm::dvec2 a_m, glm::dvec2 b_m,
                               glm::dvec2 inward, double floor_z_m, double ceiling_z_m) {
    SideOnWalls side;
    std::vector<std::pair<double, double>> stretches;
    const double length_m = glm::distance(a_m, b_m);
    if (!(length_m > 0.0) || !std::isfinite(length_m)) {
        return side;
    }
    const glm::dvec2 along = (b_m - a_m) / length_m;
    for (const FaceInPlan& face : faces) {
        // How far in front of the face each end lies; the centre line is centre_m behind it.
        const double out_a_m = glm::dot(a_m - face.origin_m, face.normal);
        const double out_b_m = glm::dot(b_m - face.origin_m, face.normal);
        const auto on_line = [&](double behind_m) {
            return std::abs(out_a_m + behind_m) <= on_face_tolerance_m &&
                   std::abs(out_b_m + behind_m) <= on_face_tolerance_m;
        };
        const bool on_face = on_line(0.0);
        if (!on_face && !on_line(face.centre_m)) {
            continue;
        }
        // The side runs along the line, one way or the other: u = u_a + rate t. On the centre
        // line it reaches from end to end of the wall, so that a room whose corners are joined
        // walls' common ends is left no stub of quad at them.
        const double u_a = glm::dot(a_m - face.origin_m, face.u);
        const double rate = glm::dot(along, face.u);
        double from_t = ((on_face ? face.from_m : face.centre_from_m) - u_a) / rate;
        double to_t = ((on_face ? face.to_m : face.centre_to_m) - u_a) / rate;
        if (from_t > to_t) {
            std::swap(from_t, to_t);
        }
        // Cut where the wall ends; within the tolerance of the side's ends, at them.
        from_t = from_t <= on_face_tolerance_m ? 0.0 : from_t;
        to_t = to_t >= length_m - on_face_tolerance_m ? length_m : to_t;
        if (!(to_t - from_t > on_face_tolerance_m)) {
            continue; // on the line, beyond the wall's reach
        }
        side.along_a_wall = true;
        if (glm::dot(face.normal, inward) > 0.0 && floor_z_m >= -on_face_tolerance_m &&
            face.height_m >= ceiling_z_m - on_face_tolerance_m) {
            stretches.emplace_back(from_t, to_t);
        }
    }
    std::ranges::sort(stretches);
    std::vector<std::pair<double, double>>& merged = side.stretches;
    for (const auto& stretch : stretches) {
        if (!merged.empty() && stretch.first <= merged.back().second + on_face_tolerance_m) {
            merged.back().second = std::max(merged.back().second, stretch.second);
        } else {
            merged.push_back(stretch);
        }
    }
    return side;
}

} // namespace

RoomSides room_sides(std::span<const FaceInPlan> faces, std::span<const glm::dvec2> outline_m,
                     double floor_z_m, double ceiling_z_m) {
    const std::size_t n = outline_m.size();
    // The room is on the left of each side when the outline runs anticlockwise (a positive
    // signed area), as geom::room_walls takes it.
    double twice_area = 0.0;
    for (std::size_t i = 0; i < n; ++i) {
        const glm::dvec2 a = outline_m[i];
        const glm::dvec2 b = outline_m[(i + 1) % n];
        twice_area += a.x * b.y - b.x * a.y;
    }
    const double left = twice_area > 0.0 ? 1.0 : -1.0;

    std::vector<glm::dvec2> cut_outline;
    std::vector<bool> cut_on_wall;
    std::vector<bool> whole_on_wall(n);
    bool along_a_wall = false;
    for (std::size_t i = 0; i < n; ++i) {
        const glm::dvec2 a = outline_m[i];
        const glm::dvec2 b = outline_m[(i + 1) % n];
        const glm::dvec2 inward = left * glm::dvec2(a.y - b.y, b.x - a.x);
        const auto [stretches, along] =
            stretches_on_faces(faces, a, b, inward, floor_z_m, ceiling_z_m);
        along_a_wall = along_a_wall || along;
        const double length_m = glm::distance(a, b);
        // Cut at each end of a stretch that is not at an end of the side.
        std::vector<double> cuts{0.0};
        for (const auto& [from_t, to_t] : stretches) {
            for (const double t : {from_t, to_t}) {
                if (t > cuts.back() + on_face_tolerance_m && t < length_m - on_face_tolerance_m) {
                    cuts.push_back(t);
                }
            }
        }
        cuts.push_back(length_m);
        for (std::size_t k = 0; k + 1 < cuts.size(); ++k) {
            const double middle = 0.5 * (cuts[k] + cuts[k + 1]);
            cut_outline.push_back(k == 0 ? a : a + (b - a) * (cuts[k] / length_m));
            cut_on_wall.push_back(std::ranges::any_of(stretches, [&](const auto& stretch) {
                return stretch.first <= middle && middle <= stretch.second;
            }));
        }
        whole_on_wall[i] = stretches.size() == 1 && stretches.front().first == 0.0 &&
                           stretches.front().second == length_m;
    }

    const bool cut = cut_outline.size() <= geom::max_outline_points;
    RoomSides sides;
    sides.along_a_wall = along_a_wall;
    sides.outline_m =
        cut ? std::move(cut_outline) : std::vector<glm::dvec2>(outline_m.begin(), outline_m.end());
    const std::vector<bool>& on_wall = cut ? cut_on_wall : whole_on_wall;
    sides.on_wall = std::make_unique<bool[]>(on_wall.size());
    for (std::size_t i = 0; i < on_wall.size(); ++i) {
        sides.on_wall[i] = on_wall[i];
        sides.any_on_wall = sides.any_on_wall || on_wall[i];
    }
    return sides;
}

} // namespace cs::world::detail
