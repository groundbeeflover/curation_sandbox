// SPDX-License-Identifier: Apache-2.0

// The skeleton 900 m from the origin, read by the engine (M2-52, #210): within compile's limit
// of 1 km (world::max_extent_m), the lux meter's direct light on the chart is what it is at the
// origin. It belongs here because the engine may not depend on the document (blueprint
// section 7), and the world's own tests may not use the engine.

#include <cs/doc/components.hpp>
#include <cs/doc/document.hpp>
#include <cs/doc/project_io.hpp>
#include <cs/engine/lux.hpp>
#include <cs/engine/scene.hpp>
#include <cs/engine/work_lux.hpp>
#include <cs/world/compile.hpp>
#include <cs/world/world.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <glm/vec3.hpp>

#include <cstddef>
#include <filesystem>
#include <string>
#include <variant>

using Catch::Matchers::WithinRel;

namespace {

cs::doc::Document skeleton() {
    return cs::doc::load_project_folder(std::filesystem::path(CS_SOURCE_DIR) /
                                        "tests/scenes/skeleton");
}

void shift(cs::doc::Vec2& p, double dx_m, double dy_m) {
    p.x += dx_m;
    p.y += dy_m;
}

// The document moved by (dx, dy, 0) in plan: rooms, walls, tracks, viewpoints, lux sensors,
// aim points and placements in plan. Things on a wall or a track move with it.
cs::doc::Document moved(const cs::doc::Document& document, double dx_m, double dy_m) {
    cs::doc::DocumentData data = document.data();
    for (auto& [id, entity] : data.entities) {
        if (entity.room) {
            for (auto& p : entity.room->outline_m) {
                shift(p, dx_m, dy_m);
            }
        }
        if (entity.wall) {
            shift(entity.wall->start_m, dx_m, dy_m);
            shift(entity.wall->end_m, dx_m, dy_m);
        }
        if (entity.track) {
            for (auto& p : entity.track->points_m) {
                shift(p, dx_m, dy_m);
            }
        }
        if (entity.viewpoint) {
            entity.viewpoint->position_m.x += dx_m;
            entity.viewpoint->position_m.y += dy_m;
        }
        if (entity.lux_sensor) {
            entity.lux_sensor->position_m.x += dx_m;
            entity.lux_sensor->position_m.y += dy_m;
        }
        if (entity.luminaire) {
            if (auto* point = std::get_if<cs::doc::AimAtPoint>(&entity.luminaire->aim)) {
                point->point_m.x += dx_m;
                point->point_m.y += dy_m;
            }
        }
        if (entity.placement) {
            if (auto* on_ceiling = std::get_if<cs::doc::OnCeiling>(&*entity.placement)) {
                shift(on_ceiling->position_m, dx_m, dy_m);
            } else if (auto* on_floor = std::get_if<cs::doc::OnFloor>(&*entity.placement)) {
                shift(on_floor->position_m, dx_m, dy_m);
            }
        }
    }
    // Through project.json, so that the loader has accepted it.
    return cs::doc::parse_project_json(cs::doc::to_project_json(cs::doc::Document(data)));
}

cs::engine::WorkLux chart_grid(const cs::world::World& world) {
    REQUIRE(world.exhibits.size() == 1);
    REQUIRE(world.lights.size() == 1);
    const cs::engine::Scene scene(world);
    cs::engine::LuxOptions options;
    options.samples = 1; // only the direct part is compared; it does not depend on samples
    return cs::engine::work_lux_grid(scene, world.exhibits.front(), options);
}

} // namespace

TEST_CASE("the skeleton moved by (900, 900, 0) m gives the chart's 25 direct lux of the unmoved "
          "skeleton",
          "[integration][world][accuracy]") {
    const cs::doc::Document near_document = skeleton();
    const cs::world::World near = cs::world::compile(near_document);
    REQUIRE(near.problems.empty());
    const cs::world::World far = cs::world::compile(moved(near_document, 900.0, 900.0));
    // Compiled whole: only warnings that lux may be wrong so far out, none left out.
    REQUIRE(far.exhibits.size() == 1);
    REQUIRE(far.lights.size() == 1);
    REQUIRE(far.instances.size() == near.instances.size());

    const cs::engine::WorkLux near_lux = chart_grid(near);
    const cs::engine::WorkLux far_lux = chart_grid(far);

    // 1e-9, well inside the issue's 0.1%. The direct part is a sum over point lights in double
    // precision, from the world's positions (the physics reviewer, #210): moving them by 900 m
    // rounds them by about 900 x 2^-53 = 1e-13 m, so the readings agree to about 1e-12 (measured:
    // 1.1e-13). Embree, whose floats are 0.061 mm apart at 900 m, only answers whether a shadow
    // ray is blocked, and a changed answer changes a reading by 100%. So any tolerance between
    // the two catches the same failures; 1e-9 also catches positions sent through float.
    for (std::size_t k = 0; k < near_lux.points.size(); ++k) {
        CAPTURE(k);
        const double expected = near_lux.points[k].reading.direct_lux.value;
        REQUIRE(expected > 0.0);
        CHECK_THAT(far_lux.points[k].reading.direct_lux.value, WithinRel(expected, 1e-9));
    }
    CHECK_THAT(far_lux.direct_lux.mean, WithinRel(near_lux.direct_lux.mean, 1e-9));
}
