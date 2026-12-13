// SPDX-License-Identifier: Apache-2.0

// Documents the loader accepts but geom or light cannot build in full (the owner's second comment
// on #61): compile never throws for them; what cannot be built is left out of the world, or shown
// in part, and listed in World::problems with its entity's id and a reason.

#include "world_checks.hpp"

#include <cs/doc/components.hpp>
#include <cs/doc/document.hpp>
#include <cs/doc/work.hpp>
#include <cs/geom/mesh.hpp>
#include <cs/geom/painting.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <glm/geometric.hpp>

#include <cmath>
#include <cstddef>
#include <limits>
#include <numbers>
#include <string>
#include <string_view>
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

constexpr double pi = std::numbers::pi;
constexpr double not_a_number = std::numeric_limits<double>::quiet_NaN();

// Whether the point lies inside the polygon in plan, by the even-odd rule: a horizontal ray from
// it crosses the outline an odd number of times. Used only for points a centimetre off an edge.
bool inside(const std::vector<dvec2>& polygon, dvec2 p) {
    bool in = false;
    for (std::size_t i = 0, j = polygon.size() - 1; i < polygon.size(); j = i++) {
        const dvec2 a = polygon[i];
        const dvec2 b = polygon[j];
        if ((a.y > p.y) != (b.y > p.y) && p.x < (b.x - a.x) * (p.y - a.y) / (b.y - a.y) + a.x) {
            in = !in;
        }
    }
    return in;
}

} // namespace

TEST_CASE("problems: a framed work 7 mm wide compiles unframed, with one problem naming it",
          "[world][accuracy]") {
    // project.json accepts any positive size, but box_frame refuses a work no wider (or higher)
    // than twice the default frame's 5 mm rebate: its sight opening would be empty.
    auto data = skeleton_data();
    auto& form = work(data, chart_work_text).form;
    double width_m = 0.73;
    double height_m = 0.92;
    SECTION("7 mm wide") {
        width_m = 0.007;
    }
    SECTION("7 mm high") {
        height_m = 0.007;
    }
    form.width_m = width_m;
    form.height_m = height_m;
    const doc::Document document = accepted(data);

    World world;
    REQUIRE_NOTHROW(world = compile(document));
    check_well_formed(world);

    REQUIRE(world.problems.size() == 1);
    CHECK(world.problems.front().entity == id(chart_text));
    CHECK_FALSE(world.problems.front().reason.empty());

    // The work is still shown, at its true size, without its frame: the gallery's floor and
    // ceiling, two instances for each of the four walls, and the painting.
    CHECK(world.instances.size() == 11);
    CHECK(instances_of(world, id(chart_text), Part::frame).empty());
    const geom::Mesh expected =
        geom::painting_quad(skeleton_face_a(), {.width_m = width_m, .height_m = height_m},
                            {.u_m = 3.0, .v_m = 1.5, .stand_off_m = 0.04});
    const geom::Mesh actual = in_world(world, the_instance(world, id(chart_text), Part::painting));
    CHECK(same_corners(actual.positions, expected.positions, issue_tolerance_m));

    // Unframed, the whole work is visible.
    const Exhibit& exhibit = the_exhibit(world, id(chart_text));
    CHECK_FALSE(exhibit.frame_instance.has_value());
    CHECK_THAT(exhibit.visible.min_m,
               VecWithin(dvec2(-width_m / 2.0, -height_m / 2.0), tolerance_m));
    CHECK_THAT(exhibit.visible.max_m, VecWithin(dvec2(width_m / 2.0, height_m / 2.0), tolerance_m));

    // Everything else is as in the skeleton.
    CHECK(instances_of(world, id(gallery_text), Part::room).size() == 2);
    CHECK(world.lights.size() == 1);
    CHECK(world.cameras.size() == 1);
}

TEST_CASE("problems: a room whose outline is not an axis-aligned rectangle gets a floor, a "
          "ceiling and walls along the sides no wall covers, with no problem",
          "[world][accuracy]") {
    // Rooms of any simple outline get floors and ceilings (M2-31, compile.hpp); a side lying on a
    // skeleton wall's face gets no quad of its own. The skeleton's walls stand on the sides of the
    // 6 x 4 m rectangle: face A of A on y = 0, of B on x = 6, of C on y = 4 and of D on x = 0.
    // Each outline is made whole in one expression: assigning initializer lists to one vector in
    // several sections sets off a false -Wstringop-overflow in GCC 16's release builds.
    struct Shape {
        std::vector<dvec2> outline;
        double area_m2 = 0.0;       // by the shoelace formula
        double free_length_m = 0.0; // of the sides on no wall's face
        std::size_t free_sides = 0;
    };
    const auto shape_for = [](int shape) -> Shape {
        switch (shape) {
        case 0:
            // The skeleton's 6 x 4 m room less its corner beyond x = 3, y = 2, anticlockwise.
            // Wall A and the chart on it stay on the outline's first side. Area 24 - 6 = 18 m^2;
            // the sides (6, 2)-(3, 2) and (3, 2)-(3, 4), 3 + 2 m, lie on no wall.
            return {{{0.0, 0.0}, {6.0, 0.0}, {6.0, 2.0}, {3.0, 2.0}, {3.0, 4.0}, {0.0, 4.0}},
                    18.0,
                    5.0,
                    2};
        case 1:
            // A square turned 45 degrees, its diagonals 4 m: area 8 m^2, no side on a wall, each
            // 2 sqrt(2) m long.
            return {{{3.0, 0.0}, {5.0, 2.0}, {3.0, 4.0}, {1.0, 2.0}},
                    8.0,
                    4.0 * 2.0 * std::numbers::sqrt2,
                    4};
        default:
            // A right triangle on walls A and D: area 12 m^2; its hypotenuse, sqrt(52) m, lies
            // on no wall.
            return {{{0.0, 0.0}, {6.0, 0.0}, {0.0, 4.0}}, 12.0, std::sqrt(52.0), 1};
        }
    };
    int index = 0;
    SECTION("L-shaped") {
        index = 0;
    }
    SECTION("a square turned 45 degrees") {
        index = 1;
    }
    SECTION("a triangle") {
        index = 2;
    }
    const Shape shape = shape_for(index);
    const std::vector<dvec2>& outline = shape.outline;

    auto data = skeleton_data();
    auto& room = entity(data, gallery_text).room;
    REQUIRE(room.has_value());
    room->outline_m.clear();
    for (const auto& p : outline) {
        room->outline_m.push_back({.x = p.x, .y = p.y});
    }
    const doc::Document document = accepted(data);

    World world;
    REQUIRE_NOTHROW(world = compile(document));
    check_well_formed(world);
    CHECK(world.problems.empty());

    // Floor, ceiling and walls, in that order, each with the default wall finish.
    const auto instances = instances_of(world, id(gallery_text), Part::room);
    REQUIRE(instances.size() == 3);
    for (const auto i : instances) {
        const auto* lambert = std::get_if<LambertMaterial>(&material_of(world, world.instances[i]));
        REQUIRE(lambert != nullptr);
        CHECK_THAT(lambert->albedo, VecWithin(dvec3(default_wall_albedo), 0.0));
    }
    const geom::Mesh floor = in_world(world, world.instances[instances[0]]);
    const geom::Mesh ceiling = in_world(world, world.instances[instances[1]]);
    CHECK_THAT(geom::area(floor), WithinRel(shape.area_m2, 1e-9));
    CHECK_THAT(geom::area(ceiling), WithinRel(shape.area_m2, 1e-9));
    CHECK_THAT(bounds(floor).max.z, WithinAbs(0.0, tolerance_m));
    CHECK_THAT(bounds(ceiling).min.z, WithinAbs(3.5, tolerance_m));

    const geom::Mesh walls = in_world(world, world.instances[instances[2]]);
    REQUIRE(walls.normals.size() == walls.positions.size());
    REQUIRE_FALSE(walls.indices.empty());

    // One quad, two triangles, per side on no wall.
    CHECK(walls.indices.size() == 6 * shape.free_sides);

    // Every normal is horizontal (to the unit tolerance), and the area is the free sides' length
    // times the height, 3.5 m. For the L, 5 x 3.5 = 17.5 m^2.
    std::size_t not_horizontal = 0;
    for (const auto& n : walls.normals) {
        if (!(std::abs(n.z) <= unit_tolerance)) {
            ++not_horizontal;
        }
    }
    CHECK(not_horizontal == 0);
    CHECK_THAT(geom::area(walls), WithinRel(shape.free_length_m * 3.5, 1e-9));

    const Box box = bounds(walls);
    CHECK_THAT(box.min.z, WithinAbs(0.0, tolerance_m));
    CHECK_THAT(box.max.z, WithinAbs(3.5, tolerance_m));

    // Facing in: a centimetre along each triangle's normal from its centre is inside the outline,
    // a centimetre against it is outside.
    std::size_t facing_out = 0;
    for (std::size_t t = 0; t + 2 < walls.indices.size(); t += 3) {
        const dvec3 a = walls.positions[walls.indices[t]];
        const dvec3 b = walls.positions[walls.indices[t + 1]];
        const dvec3 c = walls.positions[walls.indices[t + 2]];
        const dvec3 centre = (a + b + c) / 3.0;
        const dvec3 n = walls.normals[walls.indices[t]];
        const dvec2 in_front = dvec2(centre + 0.01 * n);
        const dvec2 behind = dvec2(centre - 0.01 * n);
        if (!inside(outline, in_front) || inside(outline, behind)) {
            ++facing_out;
        }
        // And the triangle winds counter-clockwise seen from that side (geom/mesh.hpp).
        CHECK(glm::dot(glm::cross(b - a, c - a), n) > 0.0);
    }
    CHECK(facing_out == 0);
}

TEST_CASE("problems: a luminaire aimed at its own position is left out, with one problem naming "
          "it",
          "[world]") {
    // The loader does not know where a placement puts a spot, so it accepts an aim point at the
    // spot's own position; light::Luminaire refuses it, having no direction to point in. In the
    // gallery's ceiling (z = 3.5) at (2, 2), the position is exactly (2, 2, 3.5), whatever the
    // order of computation.
    auto data = skeleton_data();
    auto& spot = entity(data, spot_text);
    spot.placement = doc::OnCeiling{.room = uuid(gallery_text), .position_m = {2.0, 2.0}};
    spot.luminaire->aim = doc::AimAtPoint{.point_m = {.x = 2.0, .y = 2.0, .z = 3.5}};
    const doc::Document document = accepted(data);

    World world;
    REQUIRE_NOTHROW(world = compile(document));
    check_well_formed(world);

    CHECK(world.lights.empty());
    REQUIRE(world.problems.size() == 1);
    CHECK(world.problems.front().entity == id(spot_text));
    CHECK_FALSE(world.problems.front().reason.empty());

    // The rest of the scene is untouched: the gallery's floor and ceiling, two instances for each
    // of the four walls, the painting and the frame.
    CHECK(world.instances.size() == 12);
    CHECK(world.exhibits.size() == 1);
    CHECK(world.cameras.size() == 1);
}

TEST_CASE("problems: a frame colour brighter than white is shown white, with one problem",
          "[world]") {
    // The document allows any colour of at least 0 in each channel; a Lambertian surface reflects
    // at most all the light it receives, and the engine's BRDF requires an albedo in [0, 1].
    auto data = skeleton_data();
    entity(data, chart_text).framing->colour = doc::LinearRgb{.r = 2.0, .g = 0.5, .b = 1.0};
    World world;
    REQUIRE_NOTHROW(world = compile(accepted(data)));
    check_well_formed(world);

    REQUIRE(world.problems.size() == 1);
    CHECK(world.problems.front().entity == id(chart_text));
    const Instance& frame = the_instance(world, id(chart_text), Part::frame);
    const auto* lambert = std::get_if<LambertMaterial>(&material_of(world, frame));
    REQUIRE(lambert != nullptr);
    CHECK_THAT(lambert->albedo, VecWithin(dvec3(1.0, 0.5, 1.0), 0.0));
}

TEST_CASE("problems: are ordered by entity id, whatever kind of entity they come from", "[world]") {
    // A second spot whose id sorts before the gallery's, aimed at its own position, and the
    // gallery's floor in a finish the project's library lacks: one problem each, the spot's first.
    // Built in code: the loader will refuse the missing finish once #233 checks finish ids.
    constexpr std::string_view early_spot_text = "01a1cd0d-dc00-7000-8000-000000000000";
    auto data = skeleton_data();
    doc::Entity early_spot = entity(data, spot_text);
    early_spot.placement = doc::OnCeiling{.room = uuid(gallery_text), .position_m = {2.0, 2.0}};
    early_spot.luminaire->aim = doc::AimAtPoint{.point_m = {.x = 2.0, .y = 2.0, .z = 3.5}};
    data.entities.emplace(uuid(early_spot_text), early_spot);
    entity(data, gallery_text).room->floor_finish = "no-such-finish";
    World world;
    REQUIRE_NOTHROW(world = compile(doc::Document(data)));

    REQUIRE(world.problems.size() == 2);
    CHECK(world.problems[0].entity == id(early_spot_text));
    CHECK(world.problems[1].entity == id(gallery_text));
}

// ---- Light and camera values beyond what the renderers hold (M2-52, #210) ---------------------

TEST_CASE("problems: a luminaire of more than a million lumens is left out", "[world]") {
    // The GPU keeps a spot's peak intensity as a float; the limits keep it far below 3.4e38 cd.
    // The lumens that count are the fixture type's times the dimming.
    auto data = skeleton_data();
    auto& type = data.library.fixture_types.at("generic-spot-800");
    auto& luminaire = *entity(data, spot_text).luminaire;
    type.flux_lm = 2e6;

    SECTION("2e6 lm dimmed to 0.6: 1.2e6 lm") {
        luminaire.dimming = 0.6;
        const World world = compile(accepted(data));
        CHECK(world.lights.empty());
        REQUIRE(world.problems.size() == 1);
        CHECK(world.problems.front().entity == id(spot_text));
    }
    SECTION("2e6 lm dimmed to 0.5: 1e6 lm, the limit itself") {
        luminaire.dimming = 0.5;
        const World world = compile(accepted(data));
        REQUIRE(world.lights.size() == 1);
        CHECK(world.lights.front().spot->total_lumens() == 1e6);
        CHECK(world.problems.empty());
    }
}

TEST_CASE("problems: a fixture type whose beam is narrower than 0.01 rad is left out",
          "[world][accuracy]") {
    auto data = skeleton_data();
    auto& type = data.library.fixture_types.at("generic-spot-800");

    SECTION("0.0099 rad") {
        type.beam_angle_rad = 0.0099;
        const World world = compile(accepted(data));
        CHECK(world.lights.empty());
        REQUIRE(world.problems.size() == 1);
        CHECK(world.problems.front().entity == id(spot_text));
    }
    SECTION("0.01 rad, the limit itself, at a million lumens: the peak stays far below a float's "
            "range, whatever the field angle") {
        type.beam_angle_rad = 0.01;
        // The uniform cone, the worst field angle the physics reviewer found (1.29e10 cd), a
        // wider one and the widest.
        type.field_angle_rad = GENERATE(0.01, 0.0109, 0.02, 2.0 * pi);
        type.flux_lm = 1e6;
        const World world = compile(accepted(data));
        REQUIRE(world.lights.size() == 1);
        CHECK(world.problems.empty());
        // A strict bound: inside the half beam the relative intensity 2^-(r^p) is at least 1/2,
        // and the taper starts no nearer than the half field, so the integral of the profile is
        // at least half the uniform cone's and the peak at most twice its 1e6 / (2 pi (1 - cos
        // 0.005)) = 1.273e10 cd: 2.55e10 cd, 1e28 times below a float's 3.4e38.
        CHECK(world.lights.front().spot->peak_intensity_cd() < 2.6e10);
    }
}

TEST_CASE("problems: a colour temperature outside 1667 to 25000 K is shown at the nearest end",
          "[world]") {
    // cs::cct_to_linear_rgb follows the Planckian locus only over that range and clamps outside
    // it; compile clamps first, so that the world says what is shown, and says so.
    auto data = skeleton_data();
    auto& type = data.library.fixture_types.at("generic-spot-800");
    auto& luminaire = *entity(data, spot_text).luminaire;
    double expected_k = 0.0;
    bool expect_problem = true;
    SECTION("the fixture type's, below") {
        type.colour_temperature_k = 1000.0;
        expected_k = 1667.0;
    }
    SECTION("the fixture type's, above") {
        type.colour_temperature_k = 40000.0;
        expected_k = 25000.0;
    }
    SECTION("the luminaire's own, below") {
        luminaire.colour_temperature_k = 1.0;
        expected_k = 1667.0;
    }
    SECTION("the luminaire's own, above") {
        luminaire.colour_temperature_k = 1e300;
        expected_k = 25000.0;
    }
    SECTION("the ends themselves: no problem") {
        const bool low = GENERATE(true, false);
        luminaire.colour_temperature_k = low ? 1667.0 : 25000.0;
        expected_k = low ? 1667.0 : 25000.0;
        expect_problem = false;
    }
    const World world = compile(accepted(data));
    REQUIRE(world.lights.size() == 1);
    CHECK(world.lights.front().colour_temperature_k == expected_k);
    if (expect_problem) {
        REQUIRE(world.problems.size() == 1);
        CHECK(world.problems.front().entity == id(spot_text));
    } else {
        CHECK(world.problems.empty());
    }
}

TEST_CASE("problems: a viewpoint with an impossible field of view or exposure is left out",
          "[world]") {
    // The loader refuses a field of view outside (0, pi) but accepts any finite ev100; a document
    // built in code is not checked at all, so these are compiled as they are.
    auto data = skeleton_data();
    auto& viewpoint = *entity(data, viewpoint_text).viewpoint;

    SECTION("a field of view under 0.001 rad, of pi, below 0 or NaN") {
        viewpoint.field_of_view_rad =
            GENERATE(0.0, 1e-6, 0.000999, 1e-40, pi, -0.5, 4.0, not_a_number);
    }
    SECTION("an ev100 below -10, above 30, or NaN") {
        viewpoint.ev100 = GENERATE(-10.5, 30.5, -1e300, not_a_number);
    }
    SECTION("a direction that is not finite") {
        if (GENERATE(true, false)) {
            viewpoint.yaw_rad = not_a_number;
        } else {
            viewpoint.pitch_rad = std::numeric_limits<double>::infinity();
        }
    }
    const doc::Document document(data);
    World world;
    REQUIRE_NOTHROW(world = compile(document));
    CHECK(world.cameras.empty());
    REQUIRE(world.problems.size() == 1);
    CHECK(world.problems.front().entity == id(viewpoint_text));
    CHECK(compile(document) == world); // nothing NaN reached the world
}

TEST_CASE("problems: a viewpoint at the ends of the ranges is compiled", "[world]") {
    auto data = skeleton_data();
    auto& viewpoint = *entity(data, viewpoint_text).viewpoint;
    viewpoint.ev100 = GENERATE(-10.0, 30.0);
    viewpoint.field_of_view_rad = GENERATE(0.001, std::numbers::pi - 1e-6);
    const World world = compile(accepted(data));
    CHECK(world.cameras.size() == 1);
    CHECK(world.problems.empty());
}

// ---- The problems no other test provokes ------------------------------------------------------

TEST_CASE("problems: an exhibit placed other than on a wall is left out", "[world]") {
    auto data = skeleton_data();
    entity(data, chart_text).placement =
        doc::OnFloor{.room = uuid(gallery_text), .position_m = {3.0, 2.0}};
    const World world = compile(accepted(data));
    CHECK(world.exhibits.empty());
    CHECK(instances_of(world, id(chart_text), Part::painting).empty());
    REQUIRE_FALSE(world.problems.empty());
    CHECK(world.problems.front().entity == id(chart_text));
    CAPTURE(world.problems.front().reason);
    CHECK(world.problems.front().reason.find("hung on a wall") != std::string::npos);
}

TEST_CASE("problems: an exhibit whose work or wall is not in the document is left out", "[world]") {
    auto data = skeleton_data();
    SECTION("its work is not in the document") {
        entity(data, chart_text).exhibit->work = uuid("01a1cd0d-dc00-7000-8000-0000000000ff");
    }
    SECTION("its wall is not in the document") {
        std::get<doc::OnWall>(*entity(data, chart_text).placement).wall =
            uuid("01a1cd0d-dc00-7000-8000-0000000000ff");
    }
    SECTION("its 'wall' is an entity with no Wall") {
        std::get<doc::OnWall>(*entity(data, chart_text).placement).wall = uuid(track_text);
    }
    const doc::Document document(data);
    World world;
    REQUIRE_NOTHROW(world = compile(document));
    CHECK(world.exhibits.empty());
    REQUIRE_FALSE(world.problems.empty());
    CHECK(world.problems.front().entity == id(chart_text));
    CAPTURE(world.problems.front().reason);
    CHECK(world.problems.front().reason.find("not in the document") != std::string::npos);
}

TEST_CASE("problems: a work on a wall whose ends are one point cannot be hung", "[world]") {
    // geom::wall_face_frame refuses a wall of no length: it has no direction. The loader refuses
    // it too; a document built in code is not checked. geom::wall_meshes refuses the wall itself
    // as well (M2-31), so wall A has a problem of its own, listed first by id (...03 before the
    // chart's ...07). The spot aimed at the chart follows it with one of its own.
    auto data = skeleton_data();
    entity(data, wall_a_text).wall->end_m = entity(data, wall_a_text).wall->start_m;
    const doc::Document document(data);
    World world;
    REQUIRE_NOTHROW(world = compile(document));
    CHECK(world.exhibits.empty());
    REQUIRE(world.problems.size() >= 2);
    CHECK(world.problems[0].entity == id(wall_a_text));
    CHECK(world.problems[1].entity == id(chart_text));
    CAPTURE(world.problems[1].reason);
    CHECK(world.problems[1].reason.find("cannot be hung") != std::string::npos);
}

TEST_CASE("problems: a luminaire whose fixture type is not in the library is left out", "[world]") {
    auto data = skeleton_data();
    entity(data, spot_text).luminaire->fixture_type = "no-such-fixture";
    const doc::Document document(data);
    World world;
    REQUIRE_NOTHROW(world = compile(document));
    CHECK(world.lights.empty());
    REQUIRE(world.problems.size() == 1);
    CHECK(world.problems.front().entity == id(spot_text));
    CAPTURE(world.problems.front().reason);
    CHECK(world.problems.front().reason.find("fixture type is not in") != std::string::npos);
}

TEST_CASE("problems: a luminaire on the floor, or with no placement, is left out", "[world]") {
    auto data = skeleton_data();
    auto& spot = entity(data, spot_text);
    SECTION("on the floor") {
        spot.placement = doc::OnFloor{.room = uuid(gallery_text), .position_m = {3.0, 2.0}};
    }
    SECTION("with no placement") {
        spot.placement.reset();
    }
    const World world = compile(accepted(data));
    CHECK(world.lights.empty());
    REQUIRE(world.problems.size() == 1);
    CHECK(world.problems.front().entity == id(spot_text));
    CAPTURE(world.problems.front().reason);
    CHECK(world.problems.front().reason.find("only luminaires on a track") != std::string::npos);
}

TEST_CASE("problems: a luminaire aimed at an entity with no position is left out", "[world]") {
    // A wall is an entity but has no one point to aim at.
    auto data = skeleton_data();
    entity(data, spot_text).luminaire->aim = doc::AimAtEntity{.target = uuid(wall_c_text)};
    const World world = compile(accepted(data));
    CHECK(world.lights.empty());
    REQUIRE(world.problems.size() == 1);
    CHECK(world.problems.front().entity == id(spot_text));
    CAPTURE(world.problems.front().reason);
    CHECK(world.problems.front().reason.find("no position in the world") != std::string::npos);
}

TEST_CASE("problems: a room whose ceiling is not above its floor cannot be built", "[world]") {
    // The loader requires the ceiling above the floor; a document built in code is not checked.
    // geom::room_walls refuses it, and a room with no height is left out whole.
    auto data = skeleton_data();
    auto& room = *entity(data, gallery_text).room;
    room.outline_m = {{0.0, 0.0}, {6.0, 0.0}, {0.0, 4.0}};
    room.ceiling_height_m = room.floor_height_m;
    const doc::Document document(data);
    World world;
    REQUIRE_NOTHROW(world = compile(document));
    CHECK(instances_of(world, id(gallery_text), Part::room).empty());
    REQUIRE(world.problems.size() == 1);
    CHECK(world.problems.front().entity == id(gallery_text));
    CAPTURE(world.problems.front().reason);
    CHECK(world.problems.front().reason.find("room cannot be built") != std::string::npos);
}
