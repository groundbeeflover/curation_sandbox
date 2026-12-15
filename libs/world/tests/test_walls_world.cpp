// SPDX-License-Identifier: Apache-2.0

// Walls with their openings and finishes, rooms of any outline, and works without an image in the
// render world (#72, M2-31; compile.hpp says what each becomes). The expected meshes are geom's,
// built from the same walls and outlines with geom::wall_meshes, room_floor, room_ceiling and
// room_walls, and checked against areas worked out by hand where the shapes are simple.

#include "world_checks.hpp"

#include <cs/doc/components.hpp>
#include <cs/doc/document.hpp>
#include <cs/doc/library.hpp>
#include <cs/doc/work.hpp>
#include <cs/geom/mesh.hpp>
#include <cs/geom/painting.hpp>
#include <cs/geom/room.hpp>
#include <cs/geom/walls.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <glm/geometric.hpp>
#include <glm/mat4x4.hpp>

#include <array>
#include <cmath>
#include <cstddef>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

using namespace cs::world;
using namespace cs::world::test;
using Catch::Matchers::WithinAbs;
using Catch::Matchers::WithinRel;
using glm::dvec2;
using glm::dvec3;

namespace doc = cs::doc;
namespace geom = cs::geom;

namespace {

// The issue's tolerance for face areas (AC3): 1e-9 m^2. The areas here are sums of a few dozen
// products of numbers of order 1 to 10, exact to about 1e-14 m^2, so 1e-9 m^2 is far above
// rounding in any order of computation and far below any real mistake: the smallest surface a
// wall has here, the head of a doorway, is 0.1 m^2.
constexpr double area_tolerance_m2 = 1e-9;

// Ids of the entities these tests add to the skeleton; they sort after every id of the skeleton.
constexpr std::string_view opening_text = "01a1cd0d-dc00-7000-8000-0000000000b1";
constexpr std::string_view second_opening_text = "01a1cd0d-dc00-7000-8000-0000000000b2";
constexpr std::string_view screen_text = "01a1cd0d-dc00-7000-8000-0000000000b3";
constexpr std::string_view second_wall_b_text = "01a1cd0d-dc00-7000-8000-0000000000b4";

// AC3's L-shaped room, its six walls and the doorway in the fourth.
constexpr std::string_view l_room_text = "01a1cd0d-dc02-7000-8000-000000000001";
constexpr std::array<std::string_view, 6> l_wall_texts = {
    "01a1cd0d-dc02-7000-8000-000000000010", "01a1cd0d-dc02-7000-8000-000000000011",
    "01a1cd0d-dc02-7000-8000-000000000012", "01a1cd0d-dc02-7000-8000-000000000013",
    "01a1cd0d-dc02-7000-8000-000000000014", "01a1cd0d-dc02-7000-8000-000000000015"};
constexpr std::string_view doorway_text = "01a1cd0d-dc02-7000-8000-000000000020";

const glm::dmat4 identity(1.0);

dvec2 plan(const doc::Vec2& p) {
    return {p.x, p.y};
}

geom::Wall geom_wall(const doc::Wall& wall) {
    geom::Wall built;
    built.start_m = plan(wall.start_m);
    built.end_m = plan(wall.end_m);
    built.height_m = wall.height_m;
    built.thickness_m = wall.thickness_m;
    return built;
}

geom::Opening geom_opening(const doc::Opening& opening) {
    return {.offset_m = opening.offset_m,
            .width_m = opening.width_m,
            .sill_m = opening.sill_m,
            .height_m = opening.height_m};
}

// The meshes geom builds for every wall of the document, each with the openings that name it cut
// through, by the wall's id: geom::wall_meshes called once with every wall, as compile.hpp says.
// Every wall of the document must be one geom can build.
std::map<doc::Uuid, geom::WallMesh> geom_walls(const doc::DocumentData& data) {
    std::vector<doc::Uuid> keys;
    std::vector<geom::Wall> walls;
    std::map<doc::Uuid, std::size_t> index;
    for (const auto& [key, entity] : data.entities) {
        if (entity.wall) {
            index.emplace(key, walls.size());
            keys.push_back(key);
            walls.push_back(geom_wall(*entity.wall));
        }
    }
    for (const auto& [key, entity] : data.entities) {
        if (entity.opening) {
            const auto it = index.find(entity.opening->wall);
            if (it != index.end()) {
                walls[it->second].openings.push_back(geom_opening(*entity.opening));
            }
        }
    }
    const auto built = geom::wall_meshes(walls);
    REQUIRE(built.size() == walls.size());
    std::map<doc::Uuid, geom::WallMesh> meshes;
    for (std::size_t i = 0; i < built.size(); ++i) {
        INFO("wall " << keys[i].to_string() << ": " << built[i].problem);
        REQUIRE(built[i].mesh.has_value());
        meshes.emplace(keys[i], *built[i].mesh);
    }
    return meshes;
}

// What a wall's first instance draws (compile.hpp): face A with the reveals, the ends, the top and
// the bottom.
double face_a_side_area_m2(const geom::WallMesh& wall) {
    return geom::area(wall.face_a) + geom::area(wall.reveals) + geom::area(wall.ends) +
           geom::area(wall.top) + geom::area(wall.bottom);
}

struct WallInstances {
    const Instance* a = nullptr; // face A with the reveals, ends, top and bottom
    const Instance* b = nullptr; // face B
};

// A wall's two instances as compile.hpp describes them: Part::wall, both with the identity
// transform, face A's first.
WallInstances wall_instances(const World& world, Id entity) {
    const auto found = instances_of(world, entity, Part::wall);
    INFO("wall " << entity.to_string());
    REQUIRE(found.size() == 2);
    WallInstances instances{&world.instances[found[0]], &world.instances[found[1]]};
    CHECK(instances.a->transform == identity);
    CHECK(instances.b->transform == identity);
    return instances;
}

// The wall's instances against geom's mesh of it, to the issue's 1e-9 m^2. Face A's instance also
// holds a threshold at z = 0 under each opening that reaches the floor, its width times the
// wall's thickness (compile.hpp): threshold_m2 in all.
void check_wall_against_geom(const World& world, Id entity, const geom::WallMesh& expected,
                             double threshold_m2 = 0.0) {
    INFO("wall " << entity.to_string());
    const WallInstances wall = wall_instances(world, entity);
    CHECK_THAT(geom::area(in_world(world, *wall.a)),
               WithinAbs(face_a_side_area_m2(expected) + threshold_m2, area_tolerance_m2));
    CHECK_THAT(geom::area(in_world(world, *wall.b)),
               WithinAbs(geom::area(expected.face_b), area_tolerance_m2));
}

const LambertMaterial& lambert_of(const World& world, const Instance& instance) {
    const auto* lambert = std::get_if<LambertMaterial>(&material_of(world, instance));
    REQUIRE(lambert != nullptr);
    return *lambert;
}

// The material of a face that names no finish (compile.hpp): LambertMaterial{default_wall_albedo},
// matte (roughness 1) and not metal.
void check_default_finish(const LambertMaterial& material) {
    CHECK_THAT(material.albedo, VecWithin(dvec3(default_wall_albedo), 0.0));
    CHECK(material.roughness == 1.0);
    CHECK(material.metalness == 0.0);
    CHECK(material == LambertMaterial{dvec3(default_wall_albedo)});
}

// The material of a face whose finish the library lacks: a neutral grey, and not metal.
void check_missing_finish(const LambertMaterial& material) {
    CHECK_THAT(material.albedo, VecWithin(dvec3(missing_finish_albedo), 0.0));
    CHECK(material.roughness == missing_finish_roughness);
    CHECK(material.metalness == 0.0);
}

LambertMaterial material_of_finish(const doc::Finish& finish) {
    return {.albedo = dvec3(finish.albedo.r, finish.albedo.g, finish.albedo.b),
            .roughness = finish.roughness,
            .metalness = finish.metalness};
}

std::vector<Problem> problems_of(const World& world, Id entity) {
    std::vector<Problem> found;
    for (const auto& problem : world.problems) {
        if (problem.entity == entity) {
            found.push_back(problem);
        }
    }
    return found;
}

// How many of the mesh's normals differ from `n` by more than the unit tolerance.
std::size_t normals_not_along(const geom::Mesh& mesh, const dvec3& n) {
    std::size_t count = 0;
    for (const auto& normal : mesh.normals) {
        if (!near(normal, n, unit_tolerance)) {
            ++count;
        }
    }
    return count;
}

// The shoelace area of an outline, unsigned, and its perimeter.
double outline_area_m2(const std::vector<dvec2>& outline) {
    double twice = 0.0;
    for (std::size_t i = 0; i < outline.size(); ++i) {
        const dvec2 a = outline[i];
        const dvec2 b = outline[(i + 1) % outline.size()];
        twice += a.x * b.y - b.x * a.y;
    }
    return std::abs(twice) / 2.0;
}

double perimeter_m(const std::vector<dvec2>& outline) {
    double length = 0.0;
    for (std::size_t i = 0; i < outline.size(); ++i) {
        length += glm::length(outline[(i + 1) % outline.size()] - outline[i]);
    }
    return length;
}

doc::Entity wall_entity(const std::string& label, dvec2 start_m, dvec2 end_m, double height_m,
                        double thickness_m) {
    doc::Entity entity;
    entity.name = "Wall " + label;
    doc::Wall wall;
    wall.start_m = {.x = start_m.x, .y = start_m.y};
    wall.end_m = {.x = end_m.x, .y = end_m.y};
    wall.height_m = height_m;
    wall.thickness_m = thickness_m;
    wall.label = label;
    entity.wall = wall;
    return entity;
}

doc::Entity opening_entity(std::string_view wall_text, double offset_m, double width_m,
                           double height_m, double sill_m, doc::OpeningKind kind) {
    doc::Entity entity;
    entity.name = "Opening";
    entity.opening = doc::Opening{.wall = uuid(wall_text),
                                  .offset_m = offset_m,
                                  .width_m = width_m,
                                  .height_m = height_m,
                                  .sill_m = sill_m,
                                  .kind = kind};
    return entity;
}

doc::Entity room_entity(const std::vector<dvec2>& outline, double floor_m, double ceiling_m) {
    doc::Entity entity;
    entity.name = "Room";
    doc::Room room;
    for (const auto& p : outline) {
        room.outline_m.push_back({.x = p.x, .y = p.y});
    }
    room.floor_height_m = floor_m;
    room.ceiling_height_m = ceiling_m;
    entity.room = room;
    return entity;
}

// A document holding only a room, with the gallery's id.
doc::DocumentData room_only(const std::vector<dvec2>& outline, double floor_m, double ceiling_m) {
    doc::DocumentData data;
    data.entities.emplace(uuid(gallery_text), room_entity(outline, floor_m, ceiling_m));
    return data;
}

// Finishes for the library, with values that differ in every member from each other and from
// the defaults.
const doc::Finish sage{.name = "Sage",
                       .albedo = {.r = 0.30, .g = 0.42, .b = 0.35},
                       .roughness = 0.7,
                       .metalness = 0.0};
const doc::Finish gilt{
    .name = "Gilt", .albedo = {.r = 1.0, .g = 0.77, .b = 0.34}, .roughness = 0.3, .metalness = 1.0};
const doc::Finish oak{.name = "Oak floor",
                      .albedo = {.r = 0.35, .g = 0.22, .b = 0.12},
                      .roughness = 0.45,
                      .metalness = 0.0};
const doc::Finish plaster{.name = "Plaster",
                          .albedo = {.r = 0.85, .g = 0.84, .b = 0.82},
                          .roughness = 0.9,
                          .metalness = 0.0};

// ---- AC3's L-shaped room ----------------------------------------------------------------------

// The L-shaped room's outline, anticlockwise: 6 x 6 m less the 3 x 3 m square beyond (3, 3).
// Its area is 36 - 9 = 27 m^2 and its perimeter 6 + 3 + 3 + 3 + 3 + 6 = 24 m.
std::vector<dvec2> l_outline() {
    return {{0.0, 0.0}, {6.0, 0.0}, {6.0, 3.0}, {3.0, 3.0}, {3.0, 6.0}, {0.0, 6.0}};
}

// AC3: the L-shaped room and six walls 0.1 m thick and 3.5 m high around it, joined at their
// corners, with a doorway 1 m wide and 2.1 m high in the fourth wall. The walls' centre lines
// run anticlockwise 0.05 m outside the outline, so that each face A, on the left of its line, is
// a side of the outline, facing into the room. Each corner is one dvec2, used as one wall's end
// and the next one's start, so that the ends are bit for bit equal and geom joins them (it joins
// only exactly equal ends).
//
// The fourth wall runs from (3.05, 3.05) to (3.05, 6.05): its face A is x = 3.0 from y = 3.0 to
// 6.0, its face B x = 3.1 from y = 3.1 to 6.1. The doorway is 1.0 m from its start, from y = 4.05
// to 5.05, well inside both faces.
doc::DocumentData l_shaped_room() {
    const std::array<dvec2, 6> corners = {dvec2(-0.05, -0.05), dvec2(6.05, -0.05),
                                          dvec2(6.05, 3.05),   dvec2(3.05, 3.05),
                                          dvec2(3.05, 6.05),   dvec2(-0.05, 6.05)};
    doc::DocumentData data;
    data.entities.emplace(uuid(l_room_text), room_entity(l_outline(), 0.0, 3.5));
    for (std::size_t i = 0; i < corners.size(); ++i) {
        data.entities.emplace(uuid(l_wall_texts[i]),
                              wall_entity("L" + std::to_string(i + 1), corners[i],
                                          corners[(i + 1) % corners.size()], 3.5, 0.1));
    }
    data.entities.emplace(uuid(doorway_text), opening_entity(l_wall_texts[3], 1.0, 1.0, 2.1, 0.0,
                                                             doc::OpeningKind::door));
    return data;
}

// The L-shaped room as the wall tool closes it (M2-02): the walls' centre lines run along the
// outline, their ends at its corners, so that each face A, on the left of its line, is 0.05 m
// inside the room and the floor runs under the walls to their centre lines. `clockwise` draws
// the chain the other way round, from the last corner back, so that faces B look into the room.
// The doorway is 1.0 m from its wall's start, as in l_shaped_room. `wall_1_end_x_m` moves the
// first wall's end along the side y = 0 (6 by default, the corner it shares with the second).
doc::DocumentData l_shaped_room_on_centre_lines(bool clockwise = false,
                                                double wall_1_end_x_m = 6.0) {
    std::vector<dvec2> corners = l_outline();
    doc::DocumentData data;
    data.entities.emplace(uuid(l_room_text), room_entity(l_outline(), 0.0, 3.5));
    for (std::size_t i = 0; i < corners.size(); ++i) {
        dvec2 start = corners[i];
        dvec2 end = corners[(i + 1) % corners.size()];
        if (i == 0) {
            end.x = wall_1_end_x_m;
        }
        if (clockwise) {
            std::swap(start, end);
        }
        data.entities.emplace(uuid(l_wall_texts[i]),
                              wall_entity("L" + std::to_string(i + 1), start, end, 3.5, 0.1));
    }
    data.entities.emplace(uuid(doorway_text), opening_entity(l_wall_texts[3], 1.0, 1.0, 2.1, 0.0,
                                                             doc::OpeningKind::door));
    return data;
}

} // namespace

// ---- Walls -----------------------------------------------------------------------------------

TEST_CASE("walls (AC1): every skeleton wall compiles to two Part::wall instances, face A with the "
          "rest, then face B, as geom builds them",
          "[world][accuracy]") {
    const doc::DocumentData data = skeleton_data();
    const World world = compile(doc::Document(data));
    check_well_formed(world);
    CHECK(world.problems.empty());

    const auto expected = geom_walls(data);
    REQUIRE(expected.size() == 4);
    for (const auto text : {wall_a_text, wall_b_text, wall_c_text, wall_d_text}) {
        check_wall_against_geom(world, id(text), expected.at(uuid(text)));
    }

    // By hand: walls A and C are 6 m long, B and D 4 m, all 3.5 m high and 0.1 m thick, with
    // square ends (the skeleton's walls are not joined). Face A of A: 6 x 3.5 = 21; its ends
    // 2 x 0.1 x 3.5 = 0.7, top and bottom 6 x 0.1 = 0.6 each: 22.9 m^2. Of B: 14 + 0.7 + 0.4 + 0.4
    // = 15.5 m^2. Face B as face A: 21 and 14 m^2.
    for (const auto& [text, length_m] :
         {std::pair{wall_a_text, 6.0}, std::pair{wall_b_text, 4.0}, std::pair{wall_c_text, 6.0},
          std::pair{wall_d_text, 4.0}}) {
        INFO("wall " << text);
        const WallInstances wall = wall_instances(world, id(text));
        const double face_m2 = length_m * 3.5;
        const double rest_m2 = 2.0 * 0.1 * 3.5 + 2.0 * length_m * 0.1;
        CHECK_THAT(geom::area(in_world(world, *wall.a)),
                   WithinAbs(face_m2 + rest_m2, area_tolerance_m2));
        CHECK_THAT(geom::area(in_world(world, *wall.b)), WithinAbs(face_m2, area_tolerance_m2));
    }
}

TEST_CASE("walls (AC1): face B is the side on the right of the wall's line, face A's instance "
          "holds the left",
          "[world][accuracy]") {
    // Seen from above, face A is on the left of the line from start to end and face B on the
    // right (doc::Wall). For a wall along d = (dx, dy), the right is (dy, -dx). Wall A runs along
    // +x, so face B faces -y, out of the room, and face A +y, into it.
    const doc::DocumentData data = skeleton_data();
    const World world = compile(doc::Document(data));
    for (const auto text : {wall_a_text, wall_b_text, wall_c_text, wall_d_text}) {
        INFO("wall " << text);
        const doc::Wall& wall = *data.entities.at(uuid(text)).wall;
        const dvec2 along = glm::normalize(plan(wall.end_m) - plan(wall.start_m));
        const dvec3 right(along.y, -along.x, 0.0);
        const WallInstances instances = wall_instances(world, id(text));

        const geom::Mesh face_b = in_world(world, *instances.b);
        REQUIRE_FALSE(face_b.normals.empty());
        CHECK(normals_not_along(face_b, right) == 0);

        // Face A, facing left, is in the first instance with the ends, top and bottom.
        const geom::Mesh rest = in_world(world, *instances.a);
        CHECK(normals_not_along(rest, -right) < rest.normals.size());
        CHECK(normals_not_along(rest, right) == rest.normals.size());
    }
}

TEST_CASE("walls (AC1): an opening is cut through its wall, each face losing the opening's area",
          "[world][accuracy]") {
    // Openings on wall C of the skeleton, from (6, 4.05) to (0, 4.05): 6 m long, nothing hung on
    // it. Offsets run along the centre line from its start at x = 6. Without openings each face is
    // 6 x 3.5 = 21 m^2.
    auto data = skeleton_data();
    double opening_m2 = 0.0;
    double threshold_m2 = 0.0; // under the door: 1 m by the wall's 0.1 m
    SECTION("a door 1 x 2.1 m") {
        data.entities.emplace(uuid(opening_text), opening_entity(wall_c_text, 1.0, 1.0, 2.1, 0.0,
                                                                 doc::OpeningKind::door));
        opening_m2 = 2.1;
        threshold_m2 = 0.1;
    }
    SECTION("a window 1.2 x 1.0 m on a 0.9 m sill") {
        data.entities.emplace(uuid(opening_text), opening_entity(wall_c_text, 3.0, 1.2, 1.0, 0.9,
                                                                 doc::OpeningKind::window));
        opening_m2 = 1.2;
    }
    SECTION("both, side by side") {
        data.entities.emplace(uuid(opening_text), opening_entity(wall_c_text, 1.0, 1.0, 2.1, 0.0,
                                                                 doc::OpeningKind::door));
        data.entities.emplace(
            uuid(second_opening_text),
            opening_entity(wall_c_text, 3.0, 1.2, 1.0, 0.9, doc::OpeningKind::window));
        opening_m2 = 3.3;
        threshold_m2 = 0.1;
    }
    const World world = compile(accepted(data));
    check_well_formed(world);
    CHECK(world.problems.empty());

    // Against geom, the reveals and the bottom under a door included.
    const auto expected = geom_walls(data);
    check_wall_against_geom(world, id(wall_c_text), expected.at(uuid(wall_c_text)), threshold_m2);

    // By hand: both faces lose the opening's area.
    CHECK_THAT(geom::area(expected.at(uuid(wall_c_text)).face_a),
               WithinAbs(21.0 - opening_m2, area_tolerance_m2));
    const WallInstances wall = wall_instances(world, id(wall_c_text));
    CHECK_THAT(geom::area(in_world(world, *wall.b)),
               WithinAbs(21.0 - opening_m2, area_tolerance_m2));

    // The other walls are as they were, and an opening draws nothing of its own.
    check_wall_against_geom(world, id(wall_a_text), expected.at(uuid(wall_a_text)));
    for (const auto& instance : world.instances) {
        CHECK(instance.entity != id(opening_text));
        CHECK(instance.entity != id(second_opening_text));
    }
}

TEST_CASE("walls (AC1): an opening whose wall is not a Wall gets a problem on the opening, and "
          "cuts nothing",
          "[world]") {
    // The loader refuses such a reference (check_references); a document built in code is not
    // checked, and compile must not throw for it.
    auto data = skeleton_data();
    SECTION("an entity with no Wall: the track") {
        data.entities.emplace(uuid(opening_text), opening_entity(track_text, 1.0, 1.0, 2.1, 0.0,
                                                                 doc::OpeningKind::door));
    }
    SECTION("no entity at all") {
        data.entities.emplace(uuid(opening_text),
                              opening_entity("01a1cd0d-dc00-7000-8000-0000000000ff", 1.0, 1.0, 2.1,
                                             0.0, doc::OpeningKind::door));
    }
    const doc::Document document(data);
    World world;
    REQUIRE_NOTHROW(world = compile(document));
    check_well_formed(world);

    REQUIRE(world.problems.size() == 1);
    CHECK(world.problems.front().entity == id(opening_text));
    CHECK_FALSE(world.problems.front().reason.empty());

    // Every wall is whole: 21 m^2 on each face of the 6 m walls, 14 on the 4 m ones.
    const auto skeleton_walls = geom_walls(skeleton_data());
    for (const auto text : {wall_a_text, wall_b_text, wall_c_text, wall_d_text}) {
        check_wall_against_geom(world, id(text), skeleton_walls.at(uuid(text)));
    }
}

TEST_CASE("walls (AC1): a wall geom cannot build draws nothing and has a problem naming its label",
          "[world]") {
    // Wall C, which nothing hangs on, relabelled so that its label cannot appear in a sentence by
    // chance.
    auto data = skeleton_data();
    auto& wall_c = *entity(data, wall_c_text).wall;
    wall_c.label = "North 7";
    SECTION("its ends are equal") {
        // The loader refuses it; a document built in code is not checked.
        wall_c.end_m = wall_c.start_m;
    }
    SECTION("a window over a door: two openings sharing a stretch of its length") {
        // The door from 1 to 2 m along the wall, the window from 1.5 to 2.5 m, above it.
        data.entities.emplace(uuid(opening_text), opening_entity(wall_c_text, 1.0, 1.0, 2.1, 0.0,
                                                                 doc::OpeningKind::door));
        data.entities.emplace(
            uuid(second_opening_text),
            opening_entity(wall_c_text, 1.5, 1.0, 0.8, 2.3, doc::OpeningKind::window));
    }
    const doc::Document document(data);
    World world;
    REQUIRE_NOTHROW(world = compile(document));
    check_well_formed(world);

    CHECK(instances_of(world, id(wall_c_text), Part::wall).empty());
    const auto problems = problems_of(world, id(wall_c_text));
    REQUIRE(problems.size() == 1);
    CAPTURE(problems.front().reason);
    CHECK(problems.front().reason.find("North 7") != std::string::npos);
    CHECK(world.problems.size() == 1);

    // The other walls are drawn.
    for (const auto text : {wall_a_text, wall_b_text, wall_d_text}) {
        CHECK(instances_of(world, id(text), Part::wall).size() == 2);
    }

    // Wall C is not drawn, so the gallery's side along it, y = 4, lies on no drawn wall's face
    // and keeps its quad: floor, ceiling and walls, the walls one quad 6 x 3.5 = 21 m^2 facing
    // -y, into the room.
    const auto room = instances_of(world, id(gallery_text), Part::room);
    REQUIRE(room.size() == 3);
    const geom::Mesh room_walls = in_world(world, world.instances[room[2]]);
    CHECK_THAT(geom::area(room_walls), WithinAbs(21.0, area_tolerance_m2));
    CHECK(normals_not_along(room_walls, dvec3(0.0, -1.0, 0.0)) == 0);
}

TEST_CASE("walls (AC1): a wall on no room's outline is drawn from its own mesh", "[world]") {
    // A screen in the middle of the gallery, from (2, 2) to (4, 2), 2 m high and 0.2 m thick: no
    // side of the room lies on it. By hand: face A 2 x 2 = 4, ends 2 x 0.2 x 2 = 0.8, top and
    // bottom 2 x 0.2 = 0.4 each: 5.6 m^2; face B 4 m^2.
    doc::DocumentData data;
    SECTION("in the skeleton's gallery") {
        data = skeleton_data();
    }
    SECTION("in a document with no room") {}
    data.entities.emplace(uuid(screen_text),
                          wall_entity("Screen", {2.0, 2.0}, {4.0, 2.0}, 2.0, 0.2));
    const World world = compile(accepted(data));
    check_well_formed(world);
    CHECK(world.problems.empty());

    check_wall_against_geom(world, id(screen_text), geom_walls(data).at(uuid(screen_text)));
    const WallInstances screen = wall_instances(world, id(screen_text));
    CHECK_THAT(geom::area(in_world(world, *screen.a)), WithinAbs(5.6, area_tolerance_m2));
    CHECK_THAT(geom::area(in_world(world, *screen.b)), WithinAbs(4.0, area_tolerance_m2));
    const Box box = bounds(in_world(world, *screen.a));
    CHECK_THAT(box.min, VecWithin(dvec3(2.0, 1.9, 0.0), tolerance_m));
    CHECK_THAT(box.max, VecWithin(dvec3(4.0, 2.1, 2.0), tolerance_m));
}

// ---- Finishes --------------------------------------------------------------------------------

TEST_CASE("finishes (AC1): a wall face takes its finish's albedo, roughness and metalness from "
          "the project's library",
          "[world]") {
    // Wall A in sage on face A and gilt on face B; wall B names none, so both its faces have the
    // default finish.
    auto data = skeleton_data();
    data.library.finishes.emplace("wall-sage", sage);
    data.library.finishes.emplace("wall-gilt", gilt);
    auto& wall_a = *entity(data, wall_a_text).wall;
    wall_a.finish_a = "wall-sage";
    wall_a.finish_b = "wall-gilt";
    const World world = compile(accepted(data));
    check_well_formed(world);
    CHECK(world.problems.empty());

    const WallInstances a = wall_instances(world, id(wall_a_text));
    CHECK(lambert_of(world, *a.a) == material_of_finish(sage));
    CHECK(lambert_of(world, *a.b) == material_of_finish(gilt));
    CHECK_THAT(lambert_of(world, *a.a).albedo, VecWithin(dvec3(0.30, 0.42, 0.35), 0.0));
    CHECK(lambert_of(world, *a.b).metalness == 1.0);

    const WallInstances b = wall_instances(world, id(wall_b_text));
    check_default_finish(lambert_of(world, *b.a));
    check_default_finish(lambert_of(world, *b.b));
}

TEST_CASE("finishes (AC1): a face whose finish the library lacks is a neutral grey, with a problem "
          "on its wall",
          "[world]") {
    // Until #233 checks finish ids on load, a project may name a finish it does not hold. The
    // built-in library is never read (compile.hpp), so wall-white, which it holds, is as missing
    // as any other. Built in code, since #233's loader will refuse this.
    auto data = skeleton_data();
    data.library.finishes.emplace("wall-sage", sage);
    auto& wall_a = *entity(data, wall_a_text).wall;
    const std::string missing = GENERATE(std::string("wall-missing"), std::string("wall-white"));
    const bool on_face_a = GENERATE(true, false);
    CAPTURE(missing, on_face_a);
    (on_face_a ? wall_a.finish_a : wall_a.finish_b) = missing;
    (on_face_a ? wall_a.finish_b : wall_a.finish_a) = "wall-sage";

    const doc::Document document(data);
    World world;
    REQUIRE_NOTHROW(world = compile(document));
    check_well_formed(world);

    REQUIRE(world.problems.size() == 1);
    CHECK(world.problems.front().entity == id(wall_a_text));
    CHECK_FALSE(world.problems.front().reason.empty());

    const WallInstances a = wall_instances(world, id(wall_a_text));
    check_missing_finish(lambert_of(world, on_face_a ? *a.a : *a.b));
    CHECK(lambert_of(world, on_face_a ? *a.b : *a.a) == material_of_finish(sage));
    CHECK(missing_finish_albedo == 0.5);
    CHECK(missing_finish_roughness == 0.5);
}

// ---- Rooms -----------------------------------------------------------------------------------

TEST_CASE("rooms (AC1): a room of any simple outline, either way round, is its floor, ceiling and "
          "walls, as geom builds them",
          "[world][accuracy]") {
    // A room with no Wall along it, its floor at 0.5 m and its ceiling at 3.0 m: 2.5 m high.
    // Floors at other heights than 0 are a problem only for a room with a side on a wall.
    // Each outline is made whole in one expression (test_problems.cpp says why).
    const auto outline_for = [](int shape) -> std::vector<dvec2> {
        switch (shape) {
        case 0: // An L: 6 x 4 m less the corner beyond (3, 2): area 18 m^2, perimeter 20 m.
            return {{0.0, 0.0}, {6.0, 0.0}, {6.0, 2.0}, {3.0, 2.0}, {3.0, 4.0}, {0.0, 4.0}};
        case 1: // The same L, clockwise.
            return {{0.0, 4.0}, {3.0, 4.0}, {3.0, 2.0}, {6.0, 2.0}, {6.0, 0.0}, {0.0, 0.0}};
        case 2: // A right triangle: area 12 m^2, perimeter 6 + 4 + sqrt(52) m.
            return {{0.0, 0.0}, {6.0, 0.0}, {0.0, 4.0}};
        case 3: // The same triangle, clockwise.
            return {{0.0, 0.0}, {0.0, 4.0}, {6.0, 0.0}};
        default: // A pentagon with no right angle, away from the origin.
            return {{10.0, 10.0}, {14.0, 11.0}, {15.0, 14.0}, {12.0, 16.5}, {9.5, 13.0}};
        }
    };
    const int shape = GENERATE(0, 1, 2, 3, 4);
    CAPTURE(shape);
    const std::vector<dvec2> outline = outline_for(shape);
    const World world = compile(accepted(room_only(outline, 0.5, 3.0)));
    check_well_formed(world);
    CHECK(world.problems.empty());

    const auto room = instances_of(world, id(gallery_text), Part::room);
    REQUIRE(room.size() == 3);
    REQUIRE(world.instances.size() == 3);
    const geom::Mesh floor = in_world(world, world.instances[room[0]]);
    const geom::Mesh ceiling = in_world(world, world.instances[room[1]]);
    const geom::Mesh walls = in_world(world, world.instances[room[2]]);
    for (const auto i : room) {
        CHECK(world.instances[i].transform == identity);
        check_default_finish(lambert_of(world, world.instances[i]));
    }

    // Against geom, to the issue's 1e-9 m^2.
    CHECK_THAT(geom::area(floor),
               WithinAbs(geom::area(geom::room_floor(outline, 0.5)), area_tolerance_m2));
    CHECK_THAT(geom::area(ceiling),
               WithinAbs(geom::area(geom::room_ceiling(outline, 3.0)), area_tolerance_m2));
    CHECK_THAT(geom::area(walls),
               WithinAbs(geom::area(geom::room_walls(outline, 0.5, 3.0)), area_tolerance_m2));

    // By hand: the floor and ceiling are the outline's area, the walls its perimeter times 2.5 m.
    const double area_m2 = outline_area_m2(outline);
    CHECK_THAT(geom::area(floor), WithinAbs(area_m2, area_tolerance_m2));
    CHECK_THAT(geom::area(ceiling), WithinAbs(area_m2, area_tolerance_m2));
    CHECK_THAT(geom::area(walls), WithinAbs(perimeter_m(outline) * 2.5, area_tolerance_m2));

    // The floor faces up at 0.5 m, the ceiling down at 3.0 m, whichever way the outline runs.
    CHECK(normals_not_along(floor, dvec3(0.0, 0.0, 1.0)) == 0);
    CHECK(normals_not_along(ceiling, dvec3(0.0, 0.0, -1.0)) == 0);
    CHECK_THAT(bounds(floor).min.z, WithinAbs(0.5, tolerance_m));
    CHECK_THAT(bounds(floor).max.z, WithinAbs(0.5, tolerance_m));
    CHECK_THAT(bounds(ceiling).min.z, WithinAbs(3.0, tolerance_m));
    CHECK_THAT(bounds(ceiling).max.z, WithinAbs(3.0, tolerance_m));

    // Together a closed mesh facing in (geom/room.hpp): volume minus the area times 2.5 m.
    geom::Mesh whole_room = floor;
    geom::append(whole_room, ceiling);
    geom::append(whole_room, walls);
    CHECK(geom::is_closed(whole_room));
    CHECK_THAT(geom::volume(whole_room), WithinRel(-area_m2 * 2.5, 1e-9));
}

TEST_CASE("rooms (AC1): floors and ceilings take their finishes from the project's library",
          "[world]") {
    // The skeleton's gallery 6 x 4 m: floor in oak, ceiling in plaster. Its sides all lie on the
    // walls' faces, so it has no walls instance (compile.hpp).
    auto data = skeleton_data();
    data.library.finishes.emplace("floor-oak", oak);
    data.library.finishes.emplace("ceiling-plaster", plaster);
    auto& room = *entity(data, gallery_text).room;
    room.floor_finish = "floor-oak";
    room.ceiling_finish = "ceiling-plaster";
    const World world = compile(accepted(data));
    check_well_formed(world);
    CHECK(world.problems.empty());

    const auto instances = instances_of(world, id(gallery_text), Part::room);
    REQUIRE(instances.size() == 2);
    CHECK(lambert_of(world, world.instances[instances[0]]) == material_of_finish(oak));
    CHECK(lambert_of(world, world.instances[instances[1]]) == material_of_finish(plaster));
}

TEST_CASE("rooms (AC1): a room's walls are in the default wall finish, whatever its floor's and "
          "ceiling's",
          "[world]") {
    auto data = room_only({{0.0, 0.0}, {6.0, 0.0}, {0.0, 4.0}}, 0.0, 3.0);
    data.library.finishes.emplace("floor-oak", oak);
    data.library.finishes.emplace("ceiling-plaster", plaster);
    auto& room = *entity(data, gallery_text).room;
    room.floor_finish = "floor-oak";
    room.ceiling_finish = "ceiling-plaster";
    const World world = compile(accepted(data));
    CHECK(world.problems.empty());

    const auto instances = instances_of(world, id(gallery_text), Part::room);
    REQUIRE(instances.size() == 3);
    CHECK(lambert_of(world, world.instances[instances[0]]) == material_of_finish(oak));
    CHECK(lambert_of(world, world.instances[instances[1]]) == material_of_finish(plaster));
    check_default_finish(lambert_of(world, world.instances[instances[2]]));
}

TEST_CASE("rooms (AC1): a floor or ceiling whose finish the library lacks is a neutral grey, with "
          "a problem on the room",
          "[world]") {
    auto data = room_only({{0.0, 0.0}, {6.0, 0.0}, {0.0, 4.0}}, 0.0, 3.0);
    data.library.finishes.emplace("floor-oak", oak);
    auto& room = *entity(data, gallery_text).room;
    const bool floor_missing = GENERATE(true, false);
    CAPTURE(floor_missing);
    room.floor_finish = floor_missing ? "floor-missing" : "floor-oak";
    room.ceiling_finish = floor_missing ? std::nullopt : std::optional<doc::LibraryId>("missing");
    const doc::Document document(data);
    World world;
    REQUIRE_NOTHROW(world = compile(document));
    check_well_formed(world);

    REQUIRE(world.problems.size() == 1);
    CHECK(world.problems.front().entity == id(gallery_text));

    const auto instances = instances_of(world, id(gallery_text), Part::room);
    REQUIRE(instances.size() == 3);
    const auto& floor = lambert_of(world, world.instances[instances[0]]);
    const auto& ceiling = lambert_of(world, world.instances[instances[1]]);
    if (floor_missing) {
        check_missing_finish(floor);
        check_default_finish(ceiling);
    } else {
        CHECK(floor == material_of_finish(oak));
        check_missing_finish(ceiling);
    }
}

TEST_CASE("rooms (AC1): the skeleton's gallery, every side on a wall's face, is its floor and "
          "ceiling only",
          "[world][accuracy]") {
    // Each skeleton wall's face A is one side of the outline (tests/scenes/skeleton/README.md), so
    // no side gets a quad of its own and the walls' instance is left out (compile.hpp).
    const World world = compile(skeleton());
    const auto room = instances_of(world, id(gallery_text), Part::room);
    REQUIRE(room.size() == 2);
    const std::vector<dvec2> outline = {{0.0, 0.0}, {6.0, 0.0}, {6.0, 4.0}, {0.0, 4.0}};
    const geom::Mesh floor = in_world(world, world.instances[room[0]]);
    const geom::Mesh ceiling = in_world(world, world.instances[room[1]]);
    CHECK_THAT(geom::area(floor),
               WithinAbs(geom::area(geom::room_floor(outline, 0.0)), area_tolerance_m2));
    CHECK_THAT(geom::area(ceiling),
               WithinAbs(geom::area(geom::room_ceiling(outline, 3.5)), area_tolerance_m2));
    CHECK_THAT(geom::area(floor), WithinAbs(24.0, area_tolerance_m2));
    CHECK_THAT(geom::area(ceiling), WithinAbs(24.0, area_tolerance_m2));
    CHECK(normals_not_along(floor, dvec3(0.0, 0.0, 1.0)) == 0);
    CHECK(normals_not_along(ceiling, dvec3(0.0, 0.0, -1.0)) == 0);
}

TEST_CASE("rooms (AC1): a side keeps its quad unless it lies on a drawn wall's face, within "
          "on_face_tolerance_m of its plane and within its length, looking into the room and "
          "reaching the ceiling",
          "[world][accuracy]") {
    // The gallery's side x = 6, from y = 0 to 4, and wall B, whose face A is that side in the
    // skeleton: x = 6.05 - 0.05, from y = 0 to 4.
    auto data = skeleton_data();
    auto& wall_b = *entity(data, wall_b_text).wall;
    bool keeps_quad = true;
    SECTION("wall B left out") {
        data.entities.erase(uuid(wall_b_text));
    }
    SECTION("wall B 0.1 mm further out: the side is off its face's plane") {
        wall_b.start_m.x += 1e-4;
        wall_b.end_m.x += 1e-4;
    }
    SECTION("wall B 2.5 m high, under the 3.5 m ceiling: dropping the side would open a gap") {
        wall_b.height_m = 2.5;
    }
    SECTION("wall B 0.1 m in, inside the room: its face B is on the side but looks out of it") {
        wall_b.start_m.x = 5.95;
        wall_b.end_m.x = 5.95;
    }
    SECTION("wall B 0.5 um further out: within on_face_tolerance_m, the side is on its face") {
        wall_b.start_m.x += 0.5 * on_face_tolerance_m;
        wall_b.end_m.x += 0.5 * on_face_tolerance_m;
        keeps_quad = false;
    }
    SECTION("wall B the other way round: the side lies on its face B") {
        std::swap(wall_b.start_m, wall_b.end_m);
        keeps_quad = false;
    }
    const World world = compile(accepted(data));
    check_well_formed(world);
    CHECK(world.problems.empty());

    const auto room = instances_of(world, id(gallery_text), Part::room);
    if (!keeps_quad) {
        CHECK(room.size() == 2);
        return;
    }
    // Floor, ceiling and one quad, 4 x 3.5 = 14 m^2 on x = 6, facing -x into the room.
    REQUIRE(room.size() == 3);
    const geom::Mesh walls = in_world(world, world.instances[room[2]]);
    CHECK_THAT(geom::area(walls), WithinAbs(14.0, area_tolerance_m2));
    CHECK(normals_not_along(walls, dvec3(-1.0, 0.0, 0.0)) == 0);
    const Box box = bounds(walls);
    CHECK_THAT(box.min, VecWithin(dvec3(6.0, 0.0, 0.0), tolerance_m));
    CHECK_THAT(box.max, VecWithin(dvec3(6.0, 4.0, 3.5), tolerance_m));
    CHECK(on_face_tolerance_m == 1e-6);
}

TEST_CASE("rooms (AC1): a side is cut where wall faces begin and end along it, each wall standing "
          "for its own stretch",
          "[world][accuracy]") {
    // The gallery's side x = 6, from y = 0 to 4, with wall B (face A on x = 6.0 from y = 0 to 4)
    // shortened or split in two.
    auto data = skeleton_data();
    auto& wall_b = *entity(data, wall_b_text).wall;
    SECTION("wall B 1 m short, ending at y = 3: the room keeps the last metre, 1 x 3.5 m^2") {
        wall_b.end_m.y = 3.0;
        const World world = compile(accepted(data));
        check_well_formed(world);
        CHECK(world.problems.empty());
        const auto room = instances_of(world, id(gallery_text), Part::room);
        REQUIRE(room.size() == 3);
        const geom::Mesh walls = in_world(world, world.instances[room[2]]);
        CHECK_THAT(geom::area(walls), WithinAbs(3.5, area_tolerance_m2));
        CHECK(normals_not_along(walls, dvec3(-1.0, 0.0, 0.0)) == 0);
        const Box box = bounds(walls);
        CHECK_THAT(box.min, VecWithin(dvec3(6.0, 3.0, 0.0), tolerance_m));
        CHECK_THAT(box.max, VecWithin(dvec3(6.0, 4.0, 3.5), tolerance_m));
    }
    SECTION("wall B as two walls end to end, joined at y = 2: the room keeps nothing of the side") {
        const dvec2 middle(wall_b.start_m.x, 2.0);
        doc::Entity second = entity(data, wall_b_text);
        second.wall->start_m = {.x = middle.x, .y = middle.y};
        second.wall->label = "B2";
        wall_b.end_m = {.x = middle.x, .y = middle.y};
        data.entities.emplace(uuid(second_wall_b_text), second);
        const World world = compile(accepted(data));
        check_well_formed(world);
        CHECK(world.problems.empty());
        CHECK(instances_of(world, id(gallery_text), Part::room).size() == 2);
        CHECK(instances_of(world, id(second_wall_b_text), Part::wall).size() == 2);
    }
}

TEST_CASE("walls: an opening that reaches the floor has a threshold only where no room's floor "
          "runs under it",
          "[world][accuracy]") {
    // A screen 2 m long, 0.2 m thick and 2 m high inside the skeleton's gallery, with a passage
    // 1 x 1.8 m through it. The gallery's floor already runs under the passage, so the screen has
    // no threshold there: face A's instance is geom's surfaces and nothing more.
    auto data = skeleton_data();
    data.entities.emplace(uuid(screen_text),
                          wall_entity("Screen", {2.0, 2.0}, {4.0, 2.0}, 2.0, 0.2));
    data.entities.emplace(uuid(opening_text), opening_entity(screen_text, 0.5, 1.0, 1.8, 0.0,
                                                             doc::OpeningKind::passage));
    SECTION("inside the gallery: none") {
        const World world = compile(accepted(data));
        check_well_formed(world);
        CHECK(world.problems.empty());
        check_wall_against_geom(world, id(screen_text), geom_walls(data).at(uuid(screen_text)));
    }
    SECTION("with no room: 1 x 0.2 m") {
        data.entities.erase(uuid(gallery_text));
        const World world = compile(accepted(data));
        check_well_formed(world);
        check_wall_against_geom(world, id(screen_text), geom_walls(data).at(uuid(screen_text)),
                                0.2);
    }
}

TEST_CASE("rooms: an outline that crosses itself gets its walls only, with a problem",
          "[world][accuracy]") {
    // A bow tie whose sides (0, 0)-(4, 4) and (4, 0)-(0, 2) cross at (4/3, 4/3). The loader
    // accepts it; geom::room_floor refuses it, room_walls builds it (geom/room.hpp). Its signed
    // shoelace area is -4 m^2, not 0, so room_walls has a side to face each quad to. Floor 0,
    // ceiling 3 m: walls (sqrt(32) + 4 + sqrt(20) + 2) x 3 m^2.
    const std::vector<dvec2> outline = {{0.0, 0.0}, {4.0, 4.0}, {4.0, 0.0}, {0.0, 2.0}};
    const World world = compile(accepted(room_only(outline, 0.0, 3.0)));
    check_well_formed(world);

    REQUIRE(world.problems.size() == 1);
    CHECK(world.problems.front().entity == id(gallery_text));
    CHECK_FALSE(world.problems.front().reason.empty());

    const Instance& walls_instance = the_instance(world, id(gallery_text), Part::room);
    CHECK(walls_instance.transform == identity);
    const geom::Mesh walls = in_world(world, walls_instance);
    CHECK_THAT(geom::area(walls),
               WithinAbs(geom::area(geom::room_walls(outline, 0.0, 3.0)), area_tolerance_m2));
    CHECK_THAT(geom::area(walls),
               WithinAbs((std::sqrt(32.0) + 4.0 + std::sqrt(20.0) + 2.0) * 3.0, area_tolerance_m2));
    // No floor and no ceiling: every normal is horizontal.
    for (const auto& n : walls.normals) {
        CHECK(std::abs(n.z) <= unit_tolerance);
    }
}

TEST_CASE("rooms: a room whose floor is not at z = 0 and has a side on a wall gets a problem",
          "[world]") {
    // Walls stand on z = 0 (compile.hpp), so the gallery's floor raised by 0.2 m would float above
    // the walls' bottoms.
    double floor_m = 0.0;
    SECTION("raised 0.2 m") {
        floor_m = 0.2;
    }
    SECTION("lowered 0.2 m: the sides keep their quads, and the problem says why") {
        floor_m = -0.2;
    }
    auto data = skeleton_data();
    entity(data, gallery_text).room->floor_height_m = floor_m;
    const doc::Document document = accepted(data);
    World world;
    REQUIRE_NOTHROW(world = compile(document));
    check_well_formed(world);
    const auto problems = problems_of(world, id(gallery_text));
    REQUIRE(problems.size() == 1);
    CHECK_FALSE(problems.front().reason.empty());
}

// ---- Placeholders ----------------------------------------------------------------------------

TEST_CASE("placeholders (AC2): a work without an image is a mid-grey card of its true size, "
          "flagged as a placeholder",
          "[world][accuracy]") {
    auto data = skeleton_data();
    work(data, chart_work_text).image.reset();
    const World world = compile(accepted(data));
    check_well_formed(world);
    CHECK(world.problems.empty());

    const Instance& painting = the_instance(world, id(chart_text), Part::painting);
    const auto* surface = std::get_if<PaintingSurface>(&material_of(world, painting));
    REQUIRE(surface != nullptr);
    CHECK_FALSE(surface->image.has_value());
    CHECK_THAT(surface->parameters.base.color, VecWithin(dvec3(placeholder_albedo), 0.0));
    CHECK(placeholder_albedo == 0.5);

    // Its true size, 0.73 x 0.92 m, where the chart hangs, to the 0.1 mm of the skeleton tests.
    const geom::Mesh expected =
        geom::painting_quad(skeleton_face_a(), {.width_m = 0.73, .height_m = 0.92},
                            {.u_m = 3.0, .v_m = 1.5, .stand_off_m = 0.04});
    const geom::Mesh actual = in_world(world, painting);
    CHECK(same_corners(actual.positions, expected.positions, issue_tolerance_m));
    CHECK_THAT(geom::area(actual), WithinRel(0.73 * 0.92, 1e-9));

    const Exhibit& exhibit = the_exhibit(world, id(chart_text));
    CHECK(exhibit.placeholder);
    CHECK_THAT(exhibit.work_size_m, VecWithin(dvec2(0.73, 0.92), tolerance_m));
    CHECK(world.instances[exhibit.painting_instance] == painting);
}

TEST_CASE("placeholders (AC2): a work with an image is not a placeholder", "[world]") {
    const World world = compile(skeleton());
    CHECK_FALSE(the_exhibit(world, id(chart_text)).placeholder);
    const Instance& painting = the_instance(world, id(chart_text), Part::painting);
    const auto* surface = std::get_if<PaintingSurface>(&material_of(world, painting));
    REQUIRE(surface != nullptr);
    CHECK(surface->image.has_value());
}

// ---- AC3 -------------------------------------------------------------------------------------

TEST_CASE("AC3: an L-shaped room of six joined walls with a 1 x 2.1 m doorway compiles to meshes "
          "whose areas match geom's within 1e-9 m^2",
          "[world][accuracy]") {
    const doc::DocumentData data = l_shaped_room();
    const World world = compile(accepted(data));
    check_well_formed(world);
    CHECK(world.problems.empty());

    const auto expected = geom_walls(data);
    REQUIRE(expected.size() == 6);

    // The test's own construction first: geom joined the walls. Joined, the faces A run exactly
    // along the outline, 24 m, and the faces B along the outline 0.1 m further out, (6.2 + 3.2 +
    // 3.0 + 3.0 + 3.2 + 6.2) = 24.8 m; both 3.5 m high, less the doorway's 1 x 2.1 m. Unjoined,
    // square-ended walls would give other sums.
    double faces_a_m2 = 0.0;
    double faces_b_m2 = 0.0;
    for (const auto& [key, mesh] : expected) {
        faces_a_m2 += geom::area(mesh.face_a);
        faces_b_m2 += geom::area(mesh.face_b);
    }
    CHECK_THAT(faces_a_m2, WithinAbs(24.0 * 3.5 - 2.1, area_tolerance_m2));
    CHECK_THAT(faces_b_m2, WithinAbs(24.8 * 3.5 - 2.1, area_tolerance_m2));

    // Each wall's two instances against geom; the doorway's wall also has its 1 x 0.1 m
    // threshold.
    for (const auto text : l_wall_texts) {
        check_wall_against_geom(world, id(text), expected.at(uuid(text)),
                                text == l_wall_texts[3] ? 0.1 : 0.0);
    }

    // The doorway's wall: both faces 3 x 3.5 = 10.5 m^2 less 2.1.
    const WallInstances doorway_wall = wall_instances(world, id(l_wall_texts[3]));
    CHECK_THAT(geom::area(in_world(world, *doorway_wall.b)), WithinAbs(8.4, area_tolerance_m2));
    CHECK_THAT(geom::area(expected.at(uuid(l_wall_texts[3])).face_a),
               WithinAbs(8.4, area_tolerance_m2));

    // The room: every side on a wall's face A, so its floor and ceiling only, 27 m^2 each.
    const auto room = instances_of(world, id(l_room_text), Part::room);
    REQUIRE(room.size() == 2);
    const geom::Mesh floor = in_world(world, world.instances[room[0]]);
    const geom::Mesh ceiling = in_world(world, world.instances[room[1]]);
    CHECK_THAT(geom::area(floor),
               WithinAbs(geom::area(geom::room_floor(l_outline(), 0.0)), area_tolerance_m2));
    CHECK_THAT(geom::area(ceiling),
               WithinAbs(geom::area(geom::room_ceiling(l_outline(), 3.5)), area_tolerance_m2));
    CHECK_THAT(geom::area(floor), WithinAbs(27.0, area_tolerance_m2));

    // Two instances per wall and two for the room; the doorway draws nothing of its own.
    CHECK(world.instances.size() == 14);
    CHECK(instances_of(world, id(doorway_text), Part::wall).empty());
}

TEST_CASE("AC3: the L-shaped room with its outline on its walls' centre lines, as the wall tool "
          "closes it, is its floor and ceiling only, and its doorway has the outer half of a "
          "threshold only",
          "[world][accuracy]") {
    // Every side lies on a wall's centre line, behind the face that looks into the room, so the
    // walls stand for it from end to end (compile.hpp). A room-wall quad left there would stand
    // inside the walls and across the doorway. The floor runs to the doorway's middle, on the
    // centre line, so the wall's threshold is its outer half only, 1 x 0.05 m, where no room's
    // floor runs (a next room's drawn to the centre line would leave it out too).
    bool clockwise = false;
    SECTION("the chain anticlockwise: faces A look in") {}
    SECTION("the chain clockwise: faces B look in") {
        clockwise = true;
    }
    const doc::DocumentData data = l_shaped_room_on_centre_lines(clockwise);
    const World world = compile(accepted(data));
    check_well_formed(world);
    CHECK(world.problems.empty());

    const auto expected = geom_walls(data);
    REQUIRE(expected.size() == 6);
    for (const auto text : l_wall_texts) {
        check_wall_against_geom(world, id(text), expected.at(uuid(text)),
                                text == l_wall_texts[3] ? 0.05 : 0.0);
    }

    const auto room = instances_of(world, id(l_room_text), Part::room);
    REQUIRE(room.size() == 2);
    const geom::Mesh floor = in_world(world, world.instances[room[0]]);
    const geom::Mesh ceiling = in_world(world, world.instances[room[1]]);
    CHECK_THAT(geom::area(floor), WithinAbs(27.0, area_tolerance_m2));
    CHECK_THAT(geom::area(ceiling), WithinAbs(27.0, area_tolerance_m2));
    CHECK(world.instances.size() == 14);
}

TEST_CASE("rooms: a side on the centre line of a wall shorter than it keeps its quad beyond the "
          "wall's end",
          "[world][accuracy]") {
    // The first wall runs along the side y = 0 from x = 0 to 4 only, its end square and unjoined:
    // it stands for the side from 0 to 4 (its centre line's reach, not its faces'), and the 2 m
    // beyond keep a quad 2 x 3.5 = 7 m^2, facing into the room (+y).
    const doc::DocumentData data = l_shaped_room_on_centre_lines(false, 4.0);
    const World world = compile(accepted(data));
    check_well_formed(world);
    CHECK(world.problems.empty());

    const auto room = instances_of(world, id(l_room_text), Part::room);
    REQUIRE(room.size() == 3);
    const geom::Mesh walls = in_world(world, world.instances[room[2]]);
    CHECK_THAT(geom::area(walls), WithinAbs(7.0, area_tolerance_m2));
    CHECK(normals_not_along(walls, dvec3(0.0, 1.0, 0.0)) == 0);
    for (const dvec3& p : walls.positions) {
        CHECK_THAT(p.y, WithinAbs(0.0, 1e-12));
        CHECK(p.x >= 4.0 - 1e-12);
    }
}

TEST_CASE("rooms: a room on its walls' centre lines whose floor is not at z = 0 gets a problem",
          "[world]") {
    // Walls stand on z = 0 (compile.hpp), raised or lowered, and whichever way their faces look.
    double floor_m = 0.0;
    SECTION("raised 0.2 m") {
        floor_m = 0.2;
    }
    SECTION("lowered 0.2 m") {
        floor_m = -0.2;
    }
    auto data = l_shaped_room_on_centre_lines();
    data.entities.at(uuid(l_room_text)).room->floor_height_m = floor_m;
    const World world = compile(accepted(data));
    check_well_formed(world);
    const auto problems = problems_of(world, id(l_room_text));
    REQUIRE(problems.size() == 1);
    CHECK_FALSE(problems.front().reason.empty());
}
