// SPDX-License-Identifier: Apache-2.0

#include "walls.hpp"

#include <cs/world/compile.hpp>

#include <cs/geom/wall_face.hpp>

#include <glm/geometric.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>

namespace cs::world::detail {

std::array<FaceInPlan, 2> faces_in_plan(const geom::Wall& wall, const geom::WallMesh& mesh) {
    std::array<FaceInPlan, 2> faces;
    const std::array<std::pair<geom::WallFace, const geom::Mesh*>, 2> sides{
        {{geom::WallFace::a, &mesh.face_a}, {geom::WallFace::b, &mesh.face_b}}};
    for (std::size_t k = 0; k < 2; ++k) {
        const auto [which, face_mesh] = sides[k];
        const geom::FaceFrame frame =
            geom::wall_face_frame(wall.start_m, wall.end_m, wall.thickness_m, which);
        FaceInPlan& face = faces[k];
        face.origin_m = glm::dvec2(frame.origin);
        face.u = glm::dvec2(frame.u);
        face.normal = glm::dvec2(frame.normal);
        // The face's UVs are the frame's (u, v) (walls.hpp), so u says how far along it reaches.
        if (!face_mesh->uvs.empty()) {
            const auto [least, greatest] =
                std::ranges::minmax(face_mesh->uvs, {}, [](const glm::dvec2& uv) { return uv.x; });
            face.from_m = least.x;
            face.to_m = greatest.x;
        }
    }
    return faces;
}

bool lies_on_a_face(std::span<const FaceInPlan> faces, glm::dvec2 a_m, glm::dvec2 b_m) {
    const auto on = [](const FaceInPlan& face, glm::dvec2 p_m) {
        const glm::dvec2 d = p_m - face.origin_m;
        const double along_m = glm::dot(d, face.u);
        return std::abs(glm::dot(d, face.normal)) <= on_face_tolerance_m &&
               along_m >= face.from_m - on_face_tolerance_m &&
               along_m <= face.to_m + on_face_tolerance_m;
    };
    return std::ranges::any_of(
        faces, [&](const FaceInPlan& face) { return on(face, a_m) && on(face, b_m); });
}

geom::Mesh without_sides(const geom::Mesh& room_walls, std::span<const glm::dvec2> outline_m,
                         const std::vector<bool>& drop) {
    const std::size_t sides = outline_m.size();
    const auto in_dropped_side = [&](std::span<const std::uint32_t, 3> triangle) {
        for (std::size_t i = 0; i < sides; ++i) {
            if (!drop[i]) {
                continue;
            }
            const glm::dvec2 a = outline_m[i];
            const glm::dvec2 b = outline_m[(i + 1) % sides];
            if (std::ranges::all_of(triangle, [&](std::uint32_t k) {
                    const glm::dvec2 p(room_walls.positions[k]);
                    return p == a || p == b;
                })) {
                return true;
            }
        }
        return false;
    };

    constexpr std::uint32_t unused = std::numeric_limits<std::uint32_t>::max();
    std::vector<std::uint32_t> kept_as(room_walls.positions.size(), unused);
    geom::Mesh kept;
    for (std::size_t t = 0; t + 2 < room_walls.indices.size(); t += 3) {
        const std::span<const std::uint32_t, 3> triangle(room_walls.indices.data() + t, 3);
        if (in_dropped_side(triangle)) {
            continue;
        }
        for (const std::uint32_t k : triangle) {
            if (kept_as[k] == unused) {
                kept_as[k] = static_cast<std::uint32_t>(kept.positions.size());
                kept.positions.push_back(room_walls.positions[k]);
                kept.normals.push_back(room_walls.normals[k]);
                kept.uvs.push_back(room_walls.uvs[k]);
            }
            kept.indices.push_back(kept_as[k]);
        }
    }
    return kept;
}

} // namespace cs::world::detail
