// SPDX-License-Identifier: Apache-2.0

#include "walls.hpp"

#include <cs/world/compile.hpp>

#include <cs/geom/wall_face.hpp>

#include <glm/geometric.hpp>

#include <algorithm>
#include <cmath>

namespace cs::world::detail {

std::array<FaceInPlan, 2> faces_in_plan(const geom::Wall& wall, const geom::WallMesh& mesh) {
    const auto in_plan = [&](geom::WallFace which, const geom::Mesh& face_mesh) {
        const geom::FaceFrame frame =
            geom::wall_face_frame(wall.start_m, wall.end_m, wall.thickness_m, which);
        FaceInPlan face{glm::dvec2(frame.origin), glm::dvec2(frame.u), glm::dvec2(frame.normal)};
        face.height_m = wall.height_m;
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

bool lies_on_a_face(std::span<const FaceInPlan> faces, const RoomSide& side) {
    const auto on = [](const FaceInPlan& face, glm::dvec2 p_m) {
        const glm::dvec2 d = p_m - face.origin_m;
        const double along_m = glm::dot(d, face.u);
        return std::abs(glm::dot(d, face.normal)) <= on_face_tolerance_m &&
               along_m >= face.from_m - on_face_tolerance_m &&
               along_m <= face.to_m + on_face_tolerance_m;
    };
    return std::ranges::any_of(faces, [&](const FaceInPlan& face) {
        return glm::dot(face.normal, side.inward) > 0.0 && side.floor_z_m >= -on_face_tolerance_m &&
               face.height_m >= side.ceiling_z_m - on_face_tolerance_m && on(face, side.a_m) &&
               on(face, side.b_m);
    });
}

} // namespace cs::world::detail
