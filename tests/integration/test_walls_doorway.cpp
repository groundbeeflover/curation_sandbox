// SPDX-License-Identifier: Apache-2.0

// AC3 of #72 (M2-31) under the engine's rays: an L-shaped room of six joined walls, and a second
// room beyond the wall with the doorway, compiled and built into an engine::Scene. A ray through
// the doorway reaches the next room; a ray beside it, or above it, stops at the wall. It belongs
// here because the world's own tests may not use the engine (blueprint section 7).

#include <cs/core/random.hpp>
#include <cs/doc/components.hpp>
#include <cs/doc/document.hpp>
#include <cs/doc/project_io.hpp>
#include <cs/doc/uuid.hpp>
#include <cs/engine/scene.hpp>
#include <cs/world/compile.hpp>
#include <cs/world/ids.hpp>
#include <cs/world/world.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <glm/geometric.hpp>
#include <glm/vec2.hpp>
#include <glm/vec3.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <numbers>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

using Catch::Matchers::WithinAbs;

namespace doc = cs::doc;
namespace engine = cs::engine;
namespace world = cs::world;

namespace {

constexpr std::string_view l_room_text = "01a1cd0d-dc02-7000-8000-000000000001";
constexpr std::string_view next_room_text = "01a1cd0d-dc02-7000-8000-000000000002";
constexpr std::array<std::string_view, 6> l_wall_texts = {
    "01a1cd0d-dc02-7000-8000-000000000010", "01a1cd0d-dc02-7000-8000-000000000011",
    "01a1cd0d-dc02-7000-8000-000000000012", "01a1cd0d-dc02-7000-8000-000000000013",
    "01a1cd0d-dc02-7000-8000-000000000014", "01a1cd0d-dc02-7000-8000-000000000015"};
constexpr std::string_view doorway_text = "01a1cd0d-dc02-7000-8000-000000000020";

// Embree intersects in single precision: at 6 m from the origin a float's spacing is 5e-7 m, so a
// hit point is good to a few micrometres (engine/scene.hpp). 1e-4 m is far above that and far
// below every distance that tells the surfaces apart here, the 0.1 m of a wall's thickness.
constexpr double hit_tolerance_m = 1e-4;

doc::Uuid uuid(std::string_view text) {
    const auto parsed = doc::Uuid::parse(text);
    REQUIRE(parsed.has_value());
    return *parsed;
}

world::Id id(std::string_view text) {
    return world::Id(uuid(text).bytes());
}

doc::Entity room_entity(const std::vector<glm::dvec2>& outline, double ceiling_m) {
    doc::Entity entity;
    entity.name = "Room";
    doc::Room room;
    for (const auto& p : outline) {
        room.outline_m.push_back({.x = p.x, .y = p.y});
    }
    room.floor_height_m = 0.0;
    room.ceiling_height_m = ceiling_m;
    entity.room = room;
    return entity;
}

// AC3's rooms. The L: 6 x 6 m less the 3 x 3 m square beyond (3, 3), anticlockwise, with six walls
// 0.1 m thick and 3.5 m high whose centre lines run 0.05 m outside it, so that each face A is a
// side of the outline. Each corner is one dvec2, one wall's end and the next one's start, bit for
// bit, so that geom joins them.
//
// The fourth wall runs from (3.05, 3.05) to (3.05, 6.05): face A is x = 3.0, into the L; face B
// is x = 3.1, from y = 3.1 to 6.1 (the joints' outer corners). Its doorway, 1.0 m from its start,
// 1 m wide and 2.1 m high, runs from y = 4.05 to 5.05.
//
// The next room lies beyond it: (3.1, 3.1) to (6, 6), its west side on the fourth wall's face B
// and its south side on the third wall's face B (y = 3.1, from x = 3.1 to 6.1); its east and north
// sides, x = 6 and y = 6, have no wall and keep their quads.
doc::Document two_rooms() {
    const std::array<glm::dvec2, 6> corners = {glm::dvec2(-0.05, -0.05), glm::dvec2(6.05, -0.05),
                                               glm::dvec2(6.05, 3.05),   glm::dvec2(3.05, 3.05),
                                               glm::dvec2(3.05, 6.05),   glm::dvec2(-0.05, 6.05)};
    doc::DocumentData data;
    data.entities.emplace(
        uuid(l_room_text),
        room_entity({{0.0, 0.0}, {6.0, 0.0}, {6.0, 3.0}, {3.0, 3.0}, {3.0, 6.0}, {0.0, 6.0}}, 3.5));
    data.entities.emplace(uuid(next_room_text),
                          room_entity({{3.1, 3.1}, {6.0, 3.1}, {6.0, 6.0}, {3.1, 6.0}}, 3.5));
    for (std::size_t i = 0; i < corners.size(); ++i) {
        const glm::dvec2 start = corners[i];
        const glm::dvec2 end = corners[(i + 1) % corners.size()];
        doc::Entity entity;
        entity.name = "Wall L" + std::to_string(i + 1);
        doc::Wall wall;
        wall.start_m = {.x = start.x, .y = start.y};
        wall.end_m = {.x = end.x, .y = end.y};
        wall.height_m = 3.5;
        wall.thickness_m = 0.1;
        wall.label = "L" + std::to_string(i + 1);
        entity.wall = wall;
        data.entities.emplace(uuid(l_wall_texts[i]), entity);
    }
    doc::Entity doorway;
    doorway.name = "Doorway";
    doorway.opening = doc::Opening{.wall = uuid(l_wall_texts[3]),
                                   .offset_m = 1.0,
                                   .width_m = 1.0,
                                   .height_m = 2.1,
                                   .sill_m = 0.0,
                                   .kind = doc::OpeningKind::door};
    data.entities.emplace(uuid(doorway_text), doorway);
    // Through project.json, so that the loader has accepted it.
    return doc::parse_project_json(doc::to_project_json(doc::Document(data)));
}

struct Compiled {
    world::World world;
    engine::Scene scene;
};

Compiled compiled() {
    world::World w = world::compile(two_rooms());
    engine::Scene scene(w);
    return {std::move(w), std::move(scene)};
}

const world::Instance& instance_hit(const world::World& w, const engine::Hit& hit) {
    REQUIRE(hit.instance < w.instances.size());
    return w.instances[hit.instance];
}

} // namespace

TEST_CASE("walls doorway (AC3): the two rooms compile with no problem", "[integration][world]") {
    const world::World w = world::compile(two_rooms());
    for (const auto& problem : w.problems) {
        FAIL_CHECK(problem.reason);
    }
    // Two instances per wall; the L's floor and ceiling (every side on a wall); the next room's
    // floor, ceiling and the walls along its two free sides.
    CHECK(w.instances.size() == 6 * 2 + 2 + 3);
}

TEST_CASE("walls doorway (AC3): a ray through the doorway reaches the next room",
          "[integration][world][accuracy]") {
    const Compiled c = compiled();

    SECTION("from the L, eastward at the doorway's middle, 1 m above the floor") {
        // From (1.5, 4.55, 1) along +x: through the doorway (x = 3.0 to 3.1, y = 4.05 to 5.05,
        // z = 0 to 2.1) to the next room's east quad at x = 6, 4.5 m away.
        const auto hit = c.scene.intersect({1.5, 4.55, 1.0}, {1.0, 0.0, 0.0});
        REQUIRE(hit.has_value());
        const world::Instance& instance = instance_hit(c.world, *hit);
        CHECK(instance.entity == id(next_room_text));
        CHECK(instance.part == world::Part::room);
        CHECK_THAT(hit->position_m.x, WithinAbs(6.0, hit_tolerance_m));
        CHECK_THAT(hit->distance_m, WithinAbs(4.5, hit_tolerance_m));
    }
    SECTION("just under the doorway's head") {
        const auto hit = c.scene.intersect({1.5, 4.55, 2.05}, {1.0, 0.0, 0.0});
        REQUIRE(hit.has_value());
        CHECK(instance_hit(c.world, *hit).entity == id(next_room_text));
        CHECK_THAT(hit->position_m.x, WithinAbs(6.0, hit_tolerance_m));
    }
    SECTION("from the next room, westward, to the L's far wall") {
        // From (5, 4.55, 1) along -x: through the doorway into the L, to the sixth wall's face A
        // at x = 0, 5 m away.
        const auto hit = c.scene.intersect({5.0, 4.55, 1.0}, {-1.0, 0.0, 0.0});
        REQUIRE(hit.has_value());
        const world::Instance& instance = instance_hit(c.world, *hit);
        CHECK(instance.entity == id(l_wall_texts[5]));
        CHECK(instance.part == world::Part::wall);
        CHECK_THAT(hit->position_m.x, WithinAbs(0.0, hit_tolerance_m));
        CHECK_THAT(hit->distance_m, WithinAbs(5.0, hit_tolerance_m));
    }
}

TEST_CASE("walls doorway (AC3): a ray beside or above the doorway hits the doorway's wall",
          "[integration][world][accuracy]") {
    const Compiled c = compiled();
    glm::dvec3 origin_m(0.0);
    SECTION("beside it, 0.55 m south of its jamb") {
        origin_m = {1.5, 3.5, 1.0};
    }
    SECTION("beside it, 0.45 m north of its other jamb") {
        origin_m = {1.5, 5.5, 1.0};
    }
    SECTION("above it, 0.4 m over its head") {
        origin_m = {1.5, 4.55, 2.5};
    }
    CAPTURE(origin_m.x, origin_m.y, origin_m.z);
    // Along +x to the fourth wall's face A at x = 3.0, 1.5 m away, facing back into the L.
    const auto hit = c.scene.intersect(origin_m, {1.0, 0.0, 0.0});
    REQUIRE(hit.has_value());
    const world::Instance& instance = instance_hit(c.world, *hit);
    CHECK(instance.entity == id(l_wall_texts[3]));
    CHECK(instance.part == world::Part::wall);
    CHECK_THAT(hit->position_m.x, WithinAbs(3.0, hit_tolerance_m));
    CHECK_THAT(hit->distance_m, WithinAbs(1.5, hit_tolerance_m));
    CHECK_THAT(hit->geometric_normal.x, WithinAbs(-1.0, 1e-6));
}

TEST_CASE("walls doorway: the floor is whole through the doorway, under the wall's thickness",
          "[integration][world][accuracy]") {
    // The two rooms' floors stop at the faces of the doorway's wall, x = 3.0 and 3.1. Under the
    // doorway, between them, its threshold (compile.hpp): a ray straight down at x = 3.05 hits it
    // at z = 0, and so does one slanting down from inside the L through the doorway.
    const Compiled c = compiled();
    for (const auto& [origin_m, direction] :
         {std::pair{glm::dvec3(3.05, 4.55, 1.0), glm::dvec3(0.0, 0.0, -1.0)},
          std::pair{glm::dvec3(2.0, 4.55, 1.0), glm::normalize(glm::dvec3(1.05, 0.0, -1.0))}}) {
        CAPTURE(origin_m.x, direction.x);
        const auto hit = c.scene.intersect(origin_m, direction);
        REQUIRE(hit.has_value());
        CHECK(instance_hit(c.world, *hit).entity == id(l_wall_texts[3]));
        CHECK_THAT(hit->position_m.z, WithinAbs(0.0, hit_tolerance_m));
        CHECK_THAT(hit->position_m.x, WithinAbs(3.05, hit_tolerance_m));
    }
}

TEST_CASE("walls doorway: the two rooms are closed, so that no ray from inside them escapes",
          "[integration][world]") {
    // From points in the L, in the next room and in the doorway, 4096 directions each, uniform
    // on the sphere and seeded: every ray hits a surface. The engine's indirect light and the lux
    // meter rely on it; a gap at a joint, a threshold or a side left to a wall would let some out.
    const Compiled c = compiled();
    const std::array<glm::dvec3, 4> origins{glm::dvec3(1.5, 1.5, 1.6), glm::dvec3(1.5, 5.0, 0.3),
                                            glm::dvec3(4.5, 4.5, 3.2), glm::dvec3(3.05, 4.55, 1.0)};
    for (std::uint32_t o = 0; o < origins.size(); ++o) {
        int escaped = 0;
        for (std::uint32_t k = 0; k < 4096; ++k) {
            cs::Rng rng(cs::hash_seed(72, o, k, 0, 0));
            const double z = 2.0 * rng.next_double() - 1.0;
            const double phi = 2.0 * std::numbers::pi * rng.next_double();
            const double r = std::sqrt(std::max(0.0, 1.0 - z * z));
            const glm::dvec3 direction(r * std::cos(phi), r * std::sin(phi), z);
            escaped += c.scene.intersect(origins[o], direction).has_value() ? 0 : 1;
        }
        CAPTURE(o);
        CHECK(escaped == 0);
    }
}
