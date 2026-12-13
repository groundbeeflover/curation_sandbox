// SPDX-License-Identifier: Apache-2.0

#include <cs/world/compile.hpp>

#include "walls.hpp"

#include <cs/core/colour.hpp>
#include <cs/doc/components.hpp>
#include <cs/doc/document.hpp>
#include <cs/doc/library.hpp>
#include <cs/doc/work.hpp>
#include <cs/geom/box_frame.hpp>
#include <cs/geom/painting.hpp>
#include <cs/geom/room.hpp>
#include <cs/geom/wall_face.hpp>
#include <cs/geom/walls.hpp>

#include <glm/geometric.hpp>
#include <glm/mat4x4.hpp>
#include <glm/vec4.hpp>

#include <algorithm>
#include <cmath>
#include <limits>
#include <map>
#include <memory>
#include <numbers>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

namespace cs::world {

geom::BoxFrame default_box_frame(const geom::FlatWork& work, std::optional<double> member_width_m) {
    return {work.width_m, work.height_m, member_width_m.value_or(default_frame.member_width_m),
            std::max(default_frame.depth_m, work.depth_m + default_frame.front_lip_m),
            default_frame.rebate_m};
}

namespace {

Id to_id(const doc::Uuid& id) {
    return Id{id.bytes()};
}

glm::dvec2 to_glm(const doc::Vec2& v) {
    return {v.x, v.y};
}
glm::dvec3 to_glm(const doc::Vec3& v) {
    return {v.x, v.y, v.z};
}
glm::dvec3 to_glm(const doc::LinearRgb& c) {
    return {c.r, c.g, c.b};
}

geom::WallFace to_geom(doc::WallFace face) {
    return face == doc::WallFace::a ? geom::WallFace::a : geom::WallFace::b;
}

// A face whose frame is the identity, to build a hung thing in its own coordinates.
geom::FaceFrame own_coordinates() {
    geom::FaceFrame face;
    face.u = {1.0, 0.0, 0.0};
    face.v = {0.0, 1.0, 0.0};
    face.normal = {0.0, 0.0, 1.0};
    return face;
}

// The point distance_m along a polyline from its first point, and whether the polyline was
// long enough; beyond its end, the end.
std::pair<glm::dvec2, bool> along_polyline(const std::vector<doc::Vec2>& points,
                                           double distance_m) {
    double left_m = distance_m;
    for (std::size_t i = 0; i + 1 < points.size(); ++i) {
        const glm::dvec2 a = to_glm(points[i]);
        const glm::dvec2 b = to_glm(points[i + 1]);
        const double length_m = glm::distance(a, b);
        if (left_m <= length_m && length_m > 0.0) {
            return {a + (b - a) * (left_m / length_m), true};
        }
        left_m -= length_m;
    }
    return {to_glm(points.back()), left_m <= 0.0};
}

// How far the points an entity is built from reach, against max_extent_m and far_extent_m
// (compile.hpp). A point that is not finite reaches beyond.
class Reach {
  public:
    void add(const glm::dvec3& point_m) {
        for (glm::length_t i = 0; i < 3; ++i) {
            const double distance_m = std::abs(point_m[i]);
            beyond_ = beyond_ || !(distance_m <= max_extent_m);
            far_ = far_ || distance_m > far_extent_m;
        }
    }
    void add(const doc::Vec2& point_m, double z_m) { add(glm::dvec3(point_m.x, point_m.y, z_m)); }
    // A wall stands from z = 0 to its height.
    void add(const doc::Wall& wall) {
        for (const doc::Vec2& end : {wall.start_m, wall.end_m}) {
            add(end, 0.0);
            add(end, wall.height_m);
        }
    }
    void add(const doc::Track& track) {
        for (const doc::Vec2& point : track.points_m) {
            add(point, track.height_m);
        }
    }
    // The corners of a box hung on a wall: size_m across, centred on the origin of its own
    // coordinates, from its back (z = 0) to depth_m in front, taken to the world by transform.
    void add_box(const glm::dmat4& transform, glm::dvec2 size_m, double depth_m) {
        for (const double u : {-0.5, 0.5}) {
            for (const double v : {-0.5, 0.5}) {
                for (const double w : {0.0, 1.0}) {
                    add(glm::dvec3(transform *
                                   glm::dvec4(u * size_m.x, v * size_m.y, w * depth_m, 1.0)));
                }
            }
        }
    }

    bool beyond() const { return beyond_; }
    bool far() const { return far_; }

  private:
    bool beyond_ = false;
    bool far_ = false;
};

class Compiler {
  public:
    explicit Compiler(const doc::Document& document) : document_(document) {}

    World run() {
        // Walls are built together, since their joints need every wall, and before rooms, whose
        // sides on their faces they replace.
        build_walls();
        // Lights aim at exhibits, so exhibits come first; each kind is in the order of ids.
        for (const auto& [id, entity] : document_.entities()) {
            if (entity.wall) {
                add_wall(id, *entity.wall);
            }
            // Tracks draw nothing (compile.hpp), but a curator should know of one that is out
            // of reach: what hangs on it is left out too.
            if (entity.track) {
                Reach reach;
                reach.add(*entity.track);
                within_extent(id, reach, "the track");
            }
            if (entity.room) {
                add_room(id, *entity.room);
            }
            if (entity.exhibit) {
                add_exhibit(id, entity);
            }
        }
        for (const auto& [id, entity] : document_.entities()) {
            if (entity.luminaire) {
                add_light(id, entity);
            }
        }
        for (const auto& [id, entity] : document_.entities()) {
            if (entity.viewpoint) {
                add_camera(id, *entity.viewpoint);
            }
        }
        // Each pass adds problems in id order; together, they are put in it too.
        std::ranges::stable_sort(world_.problems, {}, &Problem::entity);
        return std::move(world_);
    }

  private:
    void problem(const doc::Uuid& id, std::string reason) {
        world_.problems.push_back({to_id(id), std::move(reason)});
    }

    // Whether an entity that reaches this far may be built: not beyond max_extent_m, with a
    // problem; beyond far_extent_m, with a warning. `what` names the entity: "the room".
    bool within_extent(const doc::Uuid& id, const Reach& reach, std::string_view what) {
        static_assert(max_extent_m == 1000.0 && far_extent_m == 100.0,
                      "the problems below name the limits");
        if (reach.beyond()) {
            problem(id, std::string(what) +
                            " reaches more than 1000 m from the origin on an axis, or to a point "
                            "that is not finite, beyond which the renderers cannot place it "
                            "precisely (max_extent_m): it is left out");
            return false;
        }
        if (reach.far()) {
            problem(id, std::string(what) +
                            " reaches more than 100 m from the origin on an axis (far_extent_m): "
                            "lux near its surfaces may be wrong so far from the origin");
        }
        return true;
    }

    std::uint32_t add_instance(const doc::Uuid& id, Part part, geom::Mesh mesh, Material material,
                               const glm::dmat4& transform) {
        world_.meshes.push_back(std::move(mesh));
        world_.materials.push_back(std::move(material));
        world_.instances.push_back(
            {to_id(id), part, static_cast<std::uint32_t>(world_.meshes.size() - 1),
             static_cast<std::uint32_t>(world_.materials.size() - 1), transform});
        return static_cast<std::uint32_t>(world_.instances.size() - 1);
    }

    // The material of a face, floor or ceiling with this finish (compile.hpp); `what` names the
    // surface in a problem: "face A of wall A".
    LambertMaterial finish_material(const doc::Uuid& id,
                                    const std::optional<doc::LibraryId>& finish,
                                    std::string_view what) {
        if (!finish) {
            return LambertMaterial{glm::dvec3(default_wall_albedo)};
        }
        if (const doc::Finish* found = document_.library().find_finish(*finish)) {
            return LambertMaterial{to_glm(found->albedo), found->roughness, found->metalness};
        }
        problem(id, "the finish \"" + *finish + "\" of " + std::string(what) +
                        " is not in the project's library: it is shown neutral grey");
        return LambertMaterial{glm::dvec3(missing_finish_albedo), missing_finish_roughness};
    }

    static std::string wall_name(const doc::Wall& wall) {
        return wall.label.empty() ? std::string("the wall") : "wall " + wall.label;
    }

    // Builds every wall within reach, with its openings, joined to the others (compile.hpp).
    void build_walls() {
        std::vector<doc::Uuid> ids; // in the order of ids, as the entities are
        std::vector<geom::Wall> walls;
        for (const auto& [id, entity] : document_.entities()) {
            if (!entity.wall) {
                continue;
            }
            // One out of reach is left out of its joints too, as if it were not there.
            Reach reach;
            reach.add(*entity.wall);
            if (within_extent(id, reach, "the wall")) {
                const doc::Wall& wall = *entity.wall;
                ids.push_back(id);
                walls.push_back({to_glm(wall.start_m),
                                 to_glm(wall.end_m),
                                 wall.height_m,
                                 wall.thickness_m,
                                 {}});
            }
        }
        for (const auto& [id, entity] : document_.entities()) {
            if (!entity.opening) {
                continue;
            }
            const doc::Opening& opening = *entity.opening;
            const auto at = std::ranges::lower_bound(ids, opening.wall);
            if (at != ids.end() && *at == opening.wall) {
                walls[static_cast<std::size_t>(at - ids.begin())].openings.push_back(
                    {opening.offset_m, opening.width_m, opening.sill_m, opening.height_m});
                continue;
            }
            const doc::Entity* wall = document_.find_entity(opening.wall);
            if (wall == nullptr || !wall->wall) {
                problem(id, "the opening's wall is not a wall of the document: it is left out");
            } // else its wall is out of reach, with a problem
        }
        std::vector<geom::BuiltWall> built = geom::wall_meshes(walls);
        for (std::size_t i = 0; i < walls.size(); ++i) {
            if (built[i].mesh) {
                const auto faces = detail::faces_in_plan(walls[i], *built[i].mesh);
                faces_.insert(faces_.end(), faces.begin(), faces.end());
            }
            built_walls_.emplace(ids[i], std::move(built[i]));
        }
    }

    void add_wall(const doc::Uuid& id, const doc::Wall& wall) {
        const auto built = built_walls_.find(id);
        if (built == built_walls_.end()) {
            return; // out of reach, with a problem
        }
        if (!built->second.mesh) {
            problem(id, wall_name(wall) + " cannot be built: " + built->second.problem);
            return;
        }
        geom::WallMesh mesh = *std::exchange(built->second.mesh, std::nullopt);
        // Face A takes the surfaces between the faces too: the reveals, ends, top and bottom.
        geom::Mesh face_a = std::move(mesh.face_a);
        for (const geom::Mesh* part : {&mesh.reveals, &mesh.ends, &mesh.top, &mesh.bottom}) {
            geom::append(face_a, *part);
        }
        add_instance(id, Part::wall, std::move(face_a),
                     finish_material(id, wall.finish_a, "face A of " + wall_name(wall)),
                     glm::dmat4(1.0));
        add_instance(id, Part::wall, std::move(mesh.face_b),
                     finish_material(id, wall.finish_b, "face B of " + wall_name(wall)),
                     glm::dmat4(1.0));
    }

    void add_room(const doc::Uuid& id, const doc::Room& room) {
        Reach reach;
        for (const doc::Vec2& p : room.outline_m) {
            reach.add(p, room.floor_height_m);
            reach.add(p, room.ceiling_height_m);
        }
        if (!within_extent(id, reach, "the room")) {
            return;
        }
        std::vector<glm::dvec2> outline;
        outline.reserve(room.outline_m.size());
        for (const doc::Vec2& p : room.outline_m) {
            outline.push_back(to_glm(p));
        }
        // A side on a wall's face is the wall's to draw. The room is on the left of each side
        // when the outline runs anticlockwise (a positive signed area), as room_walls takes it.
        const std::size_t sides = outline.size();
        double twice_area = 0.0;
        for (std::size_t i = 0; i < sides; ++i) {
            const glm::dvec2 a = outline[i];
            const glm::dvec2 b = outline[(i + 1) % sides];
            twice_area += a.x * b.y - b.x * a.y;
        }
        const double left = twice_area > 0.0 ? 1.0 : -1.0;
        const auto on_wall = std::make_unique<bool[]>(sides);
        bool any_on_wall = false;
        for (std::size_t i = 0; i < sides; ++i) {
            const glm::dvec2 a = outline[i];
            const glm::dvec2 b = outline[(i + 1) % sides];
            const glm::dvec2 along = b - a;
            const detail::RoomSide side{a, b, left * glm::dvec2(-along.y, along.x),
                                        room.floor_height_m, room.ceiling_height_m};
            on_wall[i] = detail::lies_on_a_face(faces_, side);
            any_on_wall = any_on_wall || on_wall[i];
        }
        geom::Mesh walls;
        try {
            walls = geom::room_walls(outline, room.floor_height_m, room.ceiling_height_m,
                                     std::span<const bool>(on_wall.get(), sides));
        } catch (const std::logic_error& error) {
            problem(id, std::string("the room cannot be built: ") + error.what());
            return;
        }
        try {
            geom::Mesh floor = geom::room_floor(outline, room.floor_height_m);
            geom::Mesh ceiling = geom::room_ceiling(outline, room.ceiling_height_m);
            add_instance(id, Part::room, std::move(floor),
                         finish_material(id, room.floor_finish, "the room's floor"),
                         glm::dmat4(1.0));
            add_instance(id, Part::room, std::move(ceiling),
                         finish_material(id, room.ceiling_finish, "the room's ceiling"),
                         glm::dmat4(1.0));
        } catch (const std::logic_error& error) {
            // room_walls accepted the outline, so the floor refuses it for crossing itself.
            problem(id, std::string("the room is shown with its walls but no floor or ceiling: ") +
                            error.what());
        }
        if (any_on_wall && room.floor_height_m != 0.0) {
            problem(id, "the room's floor is not at z = 0, where its walls stand: the walls "
                        "do not meet its floor and ceiling as they should");
        }
        if (!walls.indices.empty()) {
            add_instance(id, Part::room, std::move(walls),
                         LambertMaterial{glm::dvec3(default_wall_albedo)}, glm::dmat4(1.0));
        }
    }

    // The transform of a thing hung on a wall: its own coordinates to the world. Throws
    // std::invalid_argument for a wall or placement geom refuses.
    static glm::dmat4 hang(const doc::Wall& wall, const doc::OnWall& on_wall) {
        const geom::FaceFrame face = geom::wall_face_frame(to_glm(wall.start_m), to_glm(wall.end_m),
                                                           wall.thickness_m, to_geom(on_wall.face));
        return geom::on_wall_transform(
            face, {on_wall.distance_m, on_wall.centre_height_m, on_wall.stand_off_m});
    }

    void add_exhibit(const doc::Uuid& id, const doc::Entity& entity) {
        if (!entity.placement) {
            return; // on the checklist, not hung
        }
        const auto* on_wall = std::get_if<doc::OnWall>(&*entity.placement);
        if (on_wall == nullptr) {
            problem(id, "only works hung on a wall are shown yet");
            return;
        }
        const doc::Work* work = document_.find_work(entity.exhibit->work);
        const doc::Entity* wall_entity = document_.find_entity(on_wall->wall);
        if (work == nullptr || wall_entity == nullptr || !wall_entity->wall) {
            problem(id, "the exhibit's work or wall is not in the document");
            return;
        }
        // A work flat on its wall stands out by min_face_offset_m, out of the wall's plane.
        const double depth_m =
            std::max(work->form.depth_m.value_or(0.0), min_face_offset_m - on_wall->stand_off_m);
        const geom::FlatWork flat{work->form.width_m, work->form.height_m, depth_m};
        // The wall's ends first: geom refuses a wall that is not finite. Only for the limit: a
        // long wall's far end says nothing of the light on a work near the origin.
        Reach wall_reach;
        wall_reach.add(*wall_entity->wall);
        if (wall_reach.beyond()) {
            within_extent(id, wall_reach, "the wall the work hangs on");
            return;
        }
        glm::dmat4 transform;
        geom::Mesh face_mesh;
        try {
            transform = hang(*wall_entity->wall, *on_wall);
            face_mesh = geom::painting_quad(own_coordinates(), flat, {});
        } catch (const std::logic_error& error) {
            problem(id, std::string("the work cannot be hung: ") + error.what());
            return;
        }
        Reach reach;
        reach.add_box(transform, {flat.width_m, flat.height_m}, flat.depth_m);
        if (!within_extent(id, reach, "the work")) {
            return;
        }

        Exhibit exhibit;
        exhibit.entity = to_id(id);
        exhibit.work = to_id(entity.exhibit->work);
        exhibit.work_size_m = {flat.width_m, flat.height_m};
        exhibit.face_centre_m = glm::dvec3(transform * glm::dvec4(0.0, 0.0, flat.depth_m, 1.0));
        exhibit.face_u = glm::dvec3(transform[0]);
        exhibit.face_v = glm::dvec3(transform[1]);
        exhibit.face_normal = glm::dvec3(transform[2]);
        exhibit.visible = {-exhibit.work_size_m / 2.0, exhibit.work_size_m / 2.0};
        exhibit.placeholder = !work->image;
        exhibit.painting_instance = add_instance(id, Part::painting, std::move(face_mesh),
                                                 painting_surface(*work), transform);

        if (entity.framing) {
            add_frame(id, *entity.framing, flat, transform, exhibit);
        }
        world_.exhibits.push_back(std::move(exhibit));
    }

    static PaintingSurface painting_surface(const doc::Work& work) {
        PaintingSurface surface;
        // Material presets are not defined yet (M2-10): the defaults, with the work's overrides.
        material::PaintingMaterial& parameters = surface.parameters;
        parameters.base.roughness =
            work.material.base_roughness.value_or(parameters.base.roughness);
        parameters.coat.weight = work.material.coat_weight.value_or(parameters.coat.weight);
        if (parameters.coat.weight > 0.0) {
            // Under varnish the paint's own highlight is off (painting_material.hpp).
            parameters.base.specular_weight = 0.0;
        }
        parameters.coat.roughness =
            work.material.coat_roughness.value_or(parameters.coat.roughness);
        if (work.image) {
            surface.image = AssetRef{work.image->sha256, work.image->extension};
        } else {
            parameters.base.color = glm::dvec3(placeholder_albedo);
        }
        return surface;
    }

    void add_frame(const doc::Uuid& id, const doc::Framing& framing, const geom::FlatWork& work,
                   const glm::dmat4& transform, Exhibit& exhibit) {
        const geom::BoxFrame frame = default_box_frame(work, framing.width_m);
        geom::Mesh mesh;
        glm::dvec2 sight_m;
        try {
            mesh = geom::box_frame(frame);
            sight_m = geom::sight_opening(frame);
        } catch (const std::logic_error& error) {
            problem(id, std::string("the frame cannot be built, so the work is shown unframed: ") +
                            error.what());
            return;
        }
        // A framing's width may be any positive number. Only for the limit: the work's own
        // corners have given any warning.
        Reach reach;
        reach.add_box(transform, sight_m + 2.0 * frame.member_width_m, frame.depth_m);
        if (reach.beyond()) {
            within_extent(id, reach, "the frame");
            return;
        }
        LambertMaterial finish{glm::dvec3(default_frame.albedo)};
        if (framing.colour) {
            // The document allows any colour of at least 0; a surface reflects at most all the
            // light it receives.
            finish.albedo = glm::min(to_glm(*framing.colour), glm::dvec3(1.0));
            if (finish.albedo != to_glm(*framing.colour)) {
                problem(id, "the frame's colour is brighter than white; it is shown white");
            }
        }
        exhibit.frame_instance = add_instance(id, Part::frame, std::move(mesh), finish, transform);
        exhibit.visible = {-sight_m / 2.0, sight_m / 2.0};
    }

    struct FixturePosition {
        glm::dvec3 point_m{0.0};
        bool beyond_track = false; // placed at the end of a track it runs past
        Reach host;                // the wall, track or room it is on, for max_extent_m only
    };

    // Where a luminaire's placement puts it; nullopt for placements luminaires cannot have yet
    // (on the floor, on a host). Throws std::invalid_argument for a wall geom refuses.
    std::optional<FixturePosition> fixture_position(const doc::Placement& placement) const {
        if (const auto* on_track = std::get_if<doc::OnTrack>(&placement)) {
            const doc::Entity* track = document_.find_entity(on_track->track);
            if (track == nullptr || !track->track || track->track->points_m.empty()) {
                return std::nullopt;
            }
            const auto [point, on] = along_polyline(track->track->points_m, on_track->distance_m);
            FixturePosition position;
            position.point_m = glm::dvec3(point, track->track->height_m);
            position.beyond_track = !on;
            position.host.add(*track->track);
            return position;
        }
        if (const auto* on_ceiling = std::get_if<doc::OnCeiling>(&placement)) {
            const doc::Entity* room = document_.find_entity(on_ceiling->room);
            if (room == nullptr || !room->room) {
                return std::nullopt;
            }
            FixturePosition position;
            position.point_m =
                glm::dvec3(to_glm(on_ceiling->position_m), room->room->ceiling_height_m);
            // A room out of reach is left out, and so is what is in its ceiling.
            for (const doc::Vec2& p : room->room->outline_m) {
                position.host.add(p, room->room->ceiling_height_m);
            }
            return position;
        }
        if (const auto* on_wall = std::get_if<doc::OnWall>(&placement)) {
            const doc::Entity* wall = document_.find_entity(on_wall->wall);
            if (wall == nullptr || !wall->wall) {
                return std::nullopt;
            }
            // The origin of the thing's own coordinates: the centre of its back. geom refuses a
            // wall that is not finite; one out of reach has no point to give, so that a
            // luminaire aimed at this one is out of reach too.
            FixturePosition position;
            position.host.add(*wall->wall);
            position.point_m = position.host.beyond()
                                   ? glm::dvec3(std::numeric_limits<double>::quiet_NaN())
                                   : glm::dvec3(hang(*wall->wall, *on_wall)[3]);
            return position;
        }
        return std::nullopt;
    }

    // The point a luminaire aimed at the entity points to: the centre of a hung exhibit's face,
    // or the position of a luminaire, viewpoint or lux sensor.
    std::optional<glm::dvec3> target_point(const doc::Uuid& target) const {
        const Id target_id = to_id(target);
        // Exhibits are in id order.
        const auto exhibit =
            std::ranges::lower_bound(world_.exhibits, target_id, {}, &Exhibit::entity);
        if (exhibit != world_.exhibits.end() && exhibit->entity == target_id) {
            return exhibit->face_centre_m;
        }
        const doc::Entity* entity = document_.find_entity(target);
        if (entity == nullptr) {
            return std::nullopt;
        }
        if (entity->luminaire && entity->placement) {
            if (const auto position = fixture_position(*entity->placement)) {
                return position->point_m;
            }
        }
        if (entity->viewpoint) {
            return to_glm(entity->viewpoint->position_m);
        }
        if (entity->lux_sensor) {
            return to_glm(entity->lux_sensor->position_m);
        }
        return std::nullopt;
    }

    std::optional<glm::dvec3> aim_point(const doc::Aim& aim) const {
        if (const auto* point = std::get_if<doc::AimAtPoint>(&aim)) {
            return to_glm(point->point_m);
        }
        return target_point(std::get<doc::AimAtEntity>(aim).target);
    }

    void add_light(const doc::Uuid& id, const doc::Entity& entity) {
        const doc::Luminaire& luminaire = *entity.luminaire;
        const doc::FixtureType* type =
            document_.library().find_fixture_type(luminaire.fixture_type);
        if (type == nullptr) {
            problem(id, "the luminaire's fixture type is not in the project's library");
            return;
        }
        if (luminaire.dimming <= 0.0) {
            return; // switched off: it emits nothing
        }
        static_assert(max_luminaire_lumens == 1e6 && min_beam_angle_rad == 0.01,
                      "the problems below name the limits");
        const double lumens = type->flux_lm * luminaire.dimming;
        if (!(lumens <= max_luminaire_lumens)) {
            problem(id, "the luminaire emits more than a million lumens, its fixture type's times "
                        "its dimming (max_luminaire_lumens): it is left out");
            return;
        }
        if (!(type->beam_angle_rad >= min_beam_angle_rad)) {
            problem(id, "the luminaire's fixture type has a beam narrower than 0.01 rad "
                        "(min_beam_angle_rad): it is left out");
            return;
        }
        try {
            const auto position =
                entity.placement ? fixture_position(*entity.placement) : std::nullopt;
            if (!position) {
                problem(id, "only luminaires on a track, on a wall or in a ceiling are shown yet");
                return;
            }
            const auto aim = aim_point(luminaire.aim);
            if (!aim) {
                problem(id, "the luminaire aims at an entity that has no position in the world");
                return;
            }
            // The aim point only for the limit: the light leaves from the luminaire, and what it
            // falls on far away gives its own warning.
            Reach aim_reach;
            aim_reach.add(*aim);
            if (aim_reach.beyond()) {
                within_extent(id, aim_reach, "the point the luminaire aims at");
                return;
            }
            // The host only for the limit, as for works: a long track's far end says nothing of
            // the light from a fixture near the origin.
            if (position->host.beyond()) {
                within_extent(id, position->host, "the wall, track or room the luminaire is on");
                return;
            }
            Reach reach;
            reach.add(position->point_m);
            if (!within_extent(id, reach, "the luminaire")) {
                return;
            }
            auto spot = std::make_shared<const light::GenericSpot>(lumens, type->beam_angle_rad,
                                                                   type->field_angle_rad);
            // cct_to_linear_rgb clamps to its range; clamped here, the world says what is shown.
            // Written so that NaN goes to the low end.
            const double wanted_k =
                luminaire.colour_temperature_k.value_or(type->colour_temperature_k);
            const double shown_k =
                !(wanted_k >= cct_min_kelvin) ? cct_min_kelvin : std::min(wanted_k, cct_max_kelvin);
            world_.lights.push_back(
                {to_id(id), light::Luminaire(position->point_m, *aim, spot), spot, shown_k});
            if (position->beyond_track) {
                problem(id, "the luminaire is beyond its track's end; it is shown at the end");
            }
            if (shown_k != wanted_k) {
                problem(id, "the luminaire's colour temperature is outside 1667 to 25000 K, the "
                            "range its colour is defined over; it is shown at the nearer end");
            }
        } catch (const std::logic_error& error) {
            problem(id, std::string("the luminaire cannot be built: ") + error.what());
        }
    }

    void add_camera(const doc::Uuid& id, const doc::Viewpoint& viewpoint) {
        // Written so that NaN fails every test.
        const double fov_rad = viewpoint.field_of_view_rad;
        static_assert(min_field_of_view_rad == 0.001, "the problem below names the limit");
        if (!(fov_rad >= min_field_of_view_rad && fov_rad < std::numbers::pi)) {
            problem(id, "the viewpoint's field of view is not between 0.001 rad "
                        "(min_field_of_view_rad) and 180 degrees: it is left out");
            return;
        }
        if (!(std::isfinite(viewpoint.yaw_rad) && std::isfinite(viewpoint.pitch_rad))) {
            problem(id, "the viewpoint's direction is not finite: it is left out");
            return;
        }
        static_assert(min_ev100 == -10.0 && max_ev100 == 30.0, "the problem below names the range");
        if (viewpoint.ev100 && !(*viewpoint.ev100 >= min_ev100 && *viewpoint.ev100 <= max_ev100)) {
            problem(id,
                    "the viewpoint's exposure is outside EV100 -10 to 30 (min_ev100, max_ev100): "
                    "it is left out");
            return;
        }
        Reach reach;
        reach.add(to_glm(viewpoint.position_m));
        if (!within_extent(id, reach, "the viewpoint")) {
            return;
        }
        const double cos_pitch = std::cos(viewpoint.pitch_rad);
        const double sin_pitch = std::sin(viewpoint.pitch_rad);
        const double cos_yaw = std::cos(viewpoint.yaw_rad);
        const double sin_yaw = std::sin(viewpoint.yaw_rad);
        Camera camera;
        camera.entity = to_id(id);
        camera.projection = Projection::perspective;
        camera.position_m = to_glm(viewpoint.position_m);
        camera.forward = {cos_pitch * cos_yaw, cos_pitch * sin_yaw, sin_pitch};
        camera.up = {-sin_pitch * cos_yaw, -sin_pitch * sin_yaw, cos_pitch};
        camera.vertical_fov_rad = viewpoint.field_of_view_rad;
        camera.ev100 = viewpoint.ev100;
        world_.cameras.push_back(camera);
    }

    const doc::Document& document_;
    World world_;
    std::map<doc::Uuid, geom::BuiltWall> built_walls_; // the walls within reach, by id
    std::vector<detail::FaceInPlan> faces_;            // the faces of the walls built
};

} // namespace

World compile(const doc::Document& document) {
    return Compiler(document).run();
}

} // namespace cs::world
