// SPDX-License-Identifier: Apache-2.0

// How far from the origin compile places things (M2-52, #210). The loader accepts any finite
// double, but the engine's rays and the GPU's float vertices lose the precision a lux reading
// needs far from the origin, and Embree refuses a ray at 1e300 m. So compile leaves out, with a
// problem naming the limit, an entity any of whose points lies beyond max_extent_m on an axis or
// is not finite, and warns about one beyond far_extent_m. The engine's lux at 900 m is
// tests/integration/test_far_skeleton_lux.cpp's, since the engine may not be used here.

#include "world_checks.hpp"

#include <cs/doc/components.hpp>
#include <cs/doc/document.hpp>
#include <cs/doc/work.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <glm/vec3.hpp>

#include <cstddef>
#include <limits>
#include <string>
#include <string_view>
#include <variant>

using namespace cs::world;
using namespace cs::world::test;
using glm::dvec3;

namespace doc = cs::doc;

namespace {

constexpr double not_a_number = std::numeric_limits<double>::quiet_NaN();
constexpr double infinity = std::numeric_limits<double>::infinity();

bool contains(const std::string& text, std::string_view part) {
    return text.find(part) != std::string::npos;
}

// The one problem of the world, which must be the entity's and name the limit of 1 km.
void check_one_beyond_problem(const World& world, std::string_view entity_text) {
    REQUIRE(world.problems.size() == 1);
    CHECK(world.problems.front().entity == id(entity_text));
    CAPTURE(world.problems.front().reason);
    CHECK(contains(world.problems.front().reason, "1000 m"));
}

// Whether some problem of the entity names the limit of 1 km.
bool has_beyond_problem(const World& world, std::string_view entity_text) {
    for (const auto& problem : world.problems) {
        if (problem.entity == id(entity_text) && contains(problem.reason, "1000 m")) {
            return true;
        }
    }
    return false;
}

// Whether some problem of the entity warns about lux so far from the origin.
bool has_far_problem(const World& world, std::string_view entity_text) {
    for (const auto& problem : world.problems) {
        if (problem.entity == id(entity_text) && contains(problem.reason, "100 m") &&
            contains(problem.reason, "lux")) {
            return true;
        }
    }
    return false;
}

void shift(doc::Vec2& p, const dvec3& by) {
    p.x += by.x;
    p.y += by.y;
}

void shift(doc::Vec3& p, const dvec3& by) {
    p.x += by.x;
    p.y += by.y;
    p.z += by.z;
}

// The whole document moved by `by`: every position in plan and every height. Placements on a
// wall or a track move with their host; a centre height is a z, so it moves too.
void move_document(doc::DocumentData& data, const dvec3& by) {
    for (auto& [id, entity] : data.entities) {
        if (entity.room) {
            for (auto& p : entity.room->outline_m) {
                shift(p, by);
            }
            entity.room->floor_height_m += by.z;
            entity.room->ceiling_height_m += by.z;
        }
        if (entity.wall) {
            shift(entity.wall->start_m, by);
            shift(entity.wall->end_m, by);
        }
        if (entity.track) {
            for (auto& p : entity.track->points_m) {
                shift(p, by);
            }
            entity.track->height_m += by.z;
        }
        if (entity.viewpoint) {
            shift(entity.viewpoint->position_m, by);
        }
        if (entity.lux_sensor) {
            shift(entity.lux_sensor->position_m, by);
        }
        if (entity.luminaire) {
            if (auto* point = std::get_if<doc::AimAtPoint>(&entity.luminaire->aim)) {
                shift(point->point_m, by);
            }
        }
        if (entity.placement) {
            if (auto* on_wall = std::get_if<doc::OnWall>(&*entity.placement)) {
                on_wall->centre_height_m += by.z;
            } else if (auto* on_ceiling = std::get_if<doc::OnCeiling>(&*entity.placement)) {
                shift(on_ceiling->position_m, by);
            } else if (auto* on_floor = std::get_if<doc::OnFloor>(&*entity.placement)) {
                shift(on_floor->position_m, by);
            }
        }
    }
}

} // namespace

TEST_CASE("extent: the limits are 1 km and 100 m", "[world]") {
    // The physics reviewer's numbers on #210 (compile.hpp gives the reasons).
    STATIC_CHECK(max_extent_m == 1000.0);
    STATIC_CHECK(far_extent_m == 100.0);
}

TEST_CASE("extent: one point at 1001 m leaves its entity out with one problem, and the rest of "
          "the world unchanged",
          "[world]") {
    const World skeleton_world = compile(skeleton());
    REQUIRE(skeleton_world.problems.empty());
    auto data = skeleton_data();

    SECTION("the viewpoint, on each axis and either side") {
        auto& position = entity(data, viewpoint_text).viewpoint->position_m;
        const int axis = GENERATE(0, 1, 2);
        const double at = GENERATE(1001.0, -1001.0);
        CAPTURE(axis, at);
        (axis == 0 ? position.x : axis == 1 ? position.y : position.z) = at;
        const World world = compile(accepted(data));
        check_well_formed(world);
        check_one_beyond_problem(world, viewpoint_text);
        CHECK(world.cameras.empty());
        World expected = skeleton_world;
        expected.cameras.clear();
        expected.problems = world.problems;
        CHECK(world == expected);
    }
    SECTION("the spot's aim point") {
        entity(data, spot_text).luminaire->aim =
            doc::AimAtPoint{.point_m = {.x = 3.0, .y = 1001.0, .z = 1.5}};
        const World world = compile(accepted(data));
        check_one_beyond_problem(world, spot_text);
        CHECK(world.lights.empty());
        World expected = skeleton_world;
        expected.lights.clear();
        expected.problems = world.problems;
        CHECK(world == expected);
    }
    SECTION("a spot in the ceiling at 1001 m, outside its room") {
        auto& spot = entity(data, spot_text);
        spot.placement = doc::OnCeiling{.room = uuid(gallery_text), .position_m = {1001.0, 2.0}};
        const World world = compile(accepted(data));
        check_one_beyond_problem(world, spot_text);
        CHECK(world.lights.empty());
        World expected = skeleton_world;
        expected.lights.clear();
        expected.problems = world.problems;
        CHECK(world == expected);
    }
    SECTION("a corner of the room's outline, or its ceiling") {
        auto& room = *entity(data, gallery_text).room;
        if (GENERATE(0, 1) == 0) {
            room.outline_m[2].x = 1001.0;
        } else {
            room.ceiling_height_m = 1001.0;
        }
        const World world = compile(accepted(data));
        check_well_formed(world);
        check_one_beyond_problem(world, gallery_text);
        // The room's floor and ceiling are gone; the walls' eight instances and the chart's two
        // are as they were, after them.
        CHECK(instances_of(world, id(gallery_text), Part::room).empty());
        REQUIRE(skeleton_world.instances.size() == 12);
        REQUIRE(world.instances.size() == 10);
        for (std::size_t i = 0; i < 10; ++i) {
            const Instance& was = skeleton_world.instances[i + 2];
            const Instance& is = world.instances[i];
            CHECK(is.entity == was.entity);
            CHECK(is.part == was.part);
            CHECK(is.transform == was.transform);
            CHECK(world.meshes[is.mesh] == skeleton_world.meshes[was.mesh]);
            CHECK(world.materials[is.material] == skeleton_world.materials[was.material]);
        }
        CHECK(world.lights == skeleton_world.lights);
        CHECK(world.cameras == skeleton_world.cameras);
        REQUIRE(world.exhibits.size() == 1);
        CHECK(world.exhibits.front().face_centre_m ==
              skeleton_world.exhibits.front().face_centre_m);
        CHECK(world.exhibits.front().visible == skeleton_world.exhibits.front().visible);
    }
}

TEST_CASE("extent: every kind of point beyond 1000 m leaves its entity out", "[world]") {
    auto data = skeleton_data();

    SECTION("a room's floor below -1000 m") {
        entity(data, gallery_text).room->floor_height_m = -1000.5;
        const World world = compile(accepted(data));
        CHECK(has_beyond_problem(world, gallery_text));
        CHECK(instances_of(world, id(gallery_text), Part::room).empty());
    }
    SECTION("a wall's end: the wall, and the work hung on it") {
        entity(data, wall_a_text).wall->end_m = {1001.0, -0.05};
        const World world = compile(accepted(data));
        check_well_formed(world);
        CHECK(has_beyond_problem(world, wall_a_text));
        CHECK(has_beyond_problem(world, chart_text));
        CHECK(world.exhibits.empty());
        CHECK(instances_of(world, id(chart_text), Part::painting).empty());
        CHECK(instances_of(world, id(chart_text), Part::frame).empty());
    }
    SECTION("a wall's end at 1e300 m, the review's reproduction") {
        entity(data, wall_a_text).wall->end_m = {1e300, -0.05};
        const World world = compile(accepted(data));
        check_well_formed(world);
        CHECK(has_beyond_problem(world, wall_a_text));
        CHECK(has_beyond_problem(world, chart_text));
        CHECK(world.exhibits.empty());
    }
    SECTION("a work's corners: 2010 m wide, or 1e200 m wide as in the review") {
        work(data, chart_work_text).form.width_m = GENERATE(2010.0, 1e200);
        const World world = compile(accepted(data));
        check_well_formed(world);
        CHECK(has_beyond_problem(world, chart_text));
        CHECK(world.exhibits.empty());
        CHECK(instances_of(world, id(chart_text), Part::painting).empty());
    }
    SECTION("a work hung at 1001 m above the floor") {
        std::get<doc::OnWall>(*entity(data, chart_text).placement).centre_height_m = 1001.0;
        const World world = compile(accepted(data));
        CHECK(has_beyond_problem(world, chart_text));
        CHECK(world.exhibits.empty());
    }
    SECTION("a fixture on a track that runs beyond 1000 m: the track, and the fixture") {
        entity(data, track_text).track->points_m[1] = {1001.0, 1.097};
        const World world = compile(accepted(data));
        CHECK(has_beyond_problem(world, track_text));
        CHECK(has_beyond_problem(world, spot_text));
        CHECK(world.lights.empty());
    }
    SECTION("a fixture on a wall whose end is at 1e300 m, or not finite") {
        entity(data, wall_c_text).wall->end_m = {GENERATE(1e300, infinity), 4.05};
        entity(data, spot_text).placement = doc::OnWall{.wall = uuid(wall_c_text),
                                                        .face = doc::WallFace::a,
                                                        .distance_m = 3.0,
                                                        .centre_height_m = 3.0,
                                                        .stand_off_m = 0.1};
        const World world = compile(doc::Document(data));
        CHECK(has_beyond_problem(world, wall_c_text));
        CHECK(has_beyond_problem(world, spot_text));
        CHECK(world.lights.empty());
    }
    SECTION("a viewpoint at 1e300 m, the review's reproduction") {
        entity(data, viewpoint_text).viewpoint->position_m = {1e300, 3.0, 1.6};
        const World world = compile(accepted(data));
        check_one_beyond_problem(world, viewpoint_text);
        CHECK(world.cameras.empty());
    }
}

TEST_CASE("extent: a point that is not finite leaves its entity out, and nothing NaN gets "
          "through",
          "[world]") {
    // The loader refuses them, but a document built in code is not checked; compile leaves them
    // out all the same. Compiling twice gives equal worlds: a NaN that reached the world would
    // make it unequal to itself (the owner's comment on #210).
    auto data = skeleton_data();
    const double bad = GENERATE(not_a_number, infinity, -infinity);
    CAPTURE(bad);
    std::string_view culprit;
    SECTION("the viewpoint's position") {
        entity(data, viewpoint_text).viewpoint->position_m.y = bad;
        culprit = viewpoint_text;
    }
    SECTION("the spot's aim point") {
        entity(data, spot_text).luminaire->aim =
            doc::AimAtPoint{.point_m = {.x = 3.0, .y = 0.0, .z = bad}};
        culprit = spot_text;
    }
    SECTION("a corner of the room") {
        entity(data, gallery_text).room->outline_m[0].x = bad;
        culprit = gallery_text;
    }
    SECTION("wall A's start, which the chart hangs on") {
        entity(data, wall_a_text).wall->start_m.x = bad;
        culprit = chart_text;
    }
    SECTION("the track") {
        entity(data, track_text).track->height_m = bad;
        culprit = spot_text;
    }
    const doc::Document document(data);
    World world;
    REQUIRE_NOTHROW(world = compile(document));
    check_well_formed(world);
    CHECK(has_beyond_problem(world, culprit));
    CHECK(compile(document) == world);
}

TEST_CASE("extent: an entity beyond 100 m and within 1000 m is compiled, with a warning",
          "[world]") {
    auto data = skeleton_data();
    auto& position = entity(data, viewpoint_text).viewpoint->position_m;

    SECTION("at 150 m") {
        position.x = 150.0;
        const World world = compile(accepted(data));
        REQUIRE(world.cameras.size() == 1);
        CHECK(world.cameras.front().position_m == dvec3(150.0, 3.0, 1.6));
        REQUIRE(world.problems.size() == 1);
        CHECK(has_far_problem(world, viewpoint_text));
    }
    SECTION("at 1000 m exactly, the limit itself") {
        position.z = -1000.0;
        const World world = compile(accepted(data));
        CHECK(world.cameras.size() == 1);
        REQUIRE(world.problems.size() == 1);
        CHECK(has_far_problem(world, viewpoint_text));
    }
    SECTION("at 100 m exactly: no warning") {
        position.y = 100.0;
        const World world = compile(accepted(data));
        CHECK(world.cameras.size() == 1);
        CHECK(world.problems.empty());
    }
}

TEST_CASE("extent: the skeleton moved by (900, 900, 0) m compiles whole, 900 m along, with a "
          "warning for every entity",
          "[world][accuracy]") {
    const World near = compile(skeleton());
    auto data = skeleton_data();
    const dvec3 by(900.0, 900.0, 0.0);
    move_document(data, by);
    const World far = compile(accepted(data));
    check_well_formed(far);

    CHECK(far.instances.size() == near.instances.size());
    CHECK(far.exhibits.size() == 1);
    CHECK(far.lights.size() == 1);
    CHECK(far.cameras.size() == 1);

    // Every problem is a warning; the room, the walls, the track, the chart, the spot and the
    // viewpoint each have one.
    for (const auto& problem : far.problems) {
        CAPTURE(problem.reason);
        CHECK(contains(problem.reason, "100 m"));
        CHECK_FALSE(contains(problem.reason, "1000 m"));
    }
    for (const std::string_view text : {gallery_text, wall_a_text, wall_c_text, track_text,
                                        chart_text, spot_text, viewpoint_text}) {
        CAPTURE(text);
        CHECK(has_far_problem(far, text));
    }

    // 900 m along, to 1e-9 m: a few additions of numbers of order 1000 in double precision are
    // exact to about 1e-13 m.
    REQUIRE(far.exhibits.size() == 1);
    CHECK_THAT(far.exhibits.front().face_centre_m,
               VecWithin(near.exhibits.front().face_centre_m + by, tolerance_m));
    REQUIRE(far.lights.size() == 1);
    CHECK_THAT(far.lights.front().luminaire.position_m(),
               VecWithin(near.lights.front().luminaire.position_m() + by, tolerance_m));
    CHECK_THAT(far.lights.front().luminaire.axis(),
               VecWithin(near.lights.front().luminaire.axis(), unit_tolerance));
    CHECK_THAT(far.cameras.front().position_m,
               VecWithin(near.cameras.front().position_m + by, tolerance_m));
}

TEST_CASE("extent: what depends on an entity out of reach, and what does not", "[world]") {
    // From the code review of #210: the frame, a ceiling's fixtures and an aim point follow their
    // host or target; a long wall's far end does not make a work near the origin far.
    auto data = skeleton_data();

    SECTION("a frame 1e200 m wide is left out; the work is shown unframed") {
        entity(data, chart_text).framing->width_m = 1e200;
        const World world = compile(accepted(data));
        check_well_formed(world);
        check_one_beyond_problem(world, chart_text);
        CHECK(contains(world.problems.front().reason, "frame"));
        const Exhibit& chart = the_exhibit(world, id(chart_text));
        CHECK_FALSE(chart.frame_instance.has_value());
        CHECK(instances_of(world, id(chart_text), Part::frame).empty());
        CHECK(world.lights.size() == 1);
    }
    SECTION("a spot in the ceiling of a room out of reach is left out with it") {
        entity(data, gallery_text).room->outline_m[2].x = 1001.0;
        entity(data, spot_text).placement =
            doc::OnCeiling{.room = uuid(gallery_text), .position_m = {2.0, 2.0}};
        const World world = compile(accepted(data));
        CHECK(has_beyond_problem(world, gallery_text));
        CHECK(has_beyond_problem(world, spot_text));
        CHECK(world.lights.empty());
    }
    SECTION("a spot aimed at a viewpoint at 1e300 m says that its aim point is out of reach") {
        entity(data, viewpoint_text).viewpoint->position_m = {1e300, 3.0, 1.6};
        entity(data, spot_text).luminaire->aim = doc::AimAtEntity{.target = uuid(viewpoint_text)};
        const World world = compile(accepted(data));
        CHECK(world.lights.empty());
        REQUIRE(has_beyond_problem(world, spot_text));
        for (const auto& problem : world.problems) {
            if (problem.entity == id(spot_text)) {
                CAPTURE(problem.reason);
                CHECK(contains(problem.reason, "aims at"));
            }
        }
    }
    SECTION("a wall running out to 150 m warns, the work hung near the origin on it does not") {
        // Face A runs from the wall's end, at x = 6, so the chart still hangs at x = 3.
        entity(data, wall_a_text).wall->start_m = {-150.0, -0.05};
        const World world = compile(accepted(data));
        REQUIRE(world.problems.size() == 1);
        CHECK(has_far_problem(world, wall_a_text));
        CHECK(world.exhibits.size() == 1);
    }
}

TEST_CASE("extent: a track running out to 150 m warns, the spot hung near the origin on it does "
          "not",
          "[world]") {
    // The physics reviewer's (#210): the warning is for a fixture's own point, as for works.
    auto data = skeleton_data();
    entity(data, track_text).track->points_m[0] = {-150.0, 1.097};
    // The spot stays where it was, 3.465 m along x: 153.465 m from the new first point.
    std::get<doc::OnTrack>(*entity(data, spot_text).placement).distance_m = 153.465;
    const World world = compile(accepted(data));
    REQUIRE(world.problems.size() == 1);
    CHECK(has_far_problem(world, track_text));
    CHECK(world.lights.size() == 1);
}
