// SPDX-License-Identifier: Apache-2.0

// The Standard tier's shadows against the engine on the skeleton project (issue #97, M2-26):
//
// - criterion 3: the tier's illuminance output over the 5 x 5 grid of engine::work_lux_points on
//   the chart is within 2% of engine::direct_lux at the same points (ADR 0002's direct-light
//   tolerance; both are deterministic sums over point lights), in every cell except those within
//   shadow_footprint_m of the frame's shadow edge; and the same rule on a denser line of points
//   across that edge, so that the shadow itself is compared;
// - criterion 1: the skeleton from its own viewpoint at 256 x 144 is within a mean FLIP of 0.05
//   of the engine's direct-only render (`cs-render tests/scenes/skeleton --tier path
//   --direct-only --size 256x144 --spp 64 --seed 1`). The images and FLIP's heat map are written
//   to the build tree's standard-out/ for the pull request.
//
// It belongs here because gpu may depend on neither doc nor engine (blueprint section 7).
// Written from the issue, its comments and the public headers (test-author), without the
// implementation. Validation messages fail these tests through gpu_validation.cpp's listener;
// devices come from libs/gpu/tests/gpu_test.hpp.

#include "../../libs/gpu/tests/gpu_test.hpp"

#include <cs/core/image.hpp>
#include <cs/core/image_compare.hpp>
#include <cs/core/image_io.hpp>
#include <cs/core/thread_pool.hpp>
#include <cs/doc/document.hpp>
#include <cs/doc/project_io.hpp>
#include <cs/engine/lux.hpp>
#include <cs/engine/path_tracer.hpp>
#include <cs/engine/scene.hpp>
#include <cs/engine/textures.hpp>
#include <cs/engine/work_lux.hpp>
#include <cs/gpu/device.hpp>
#include <cs/gpu/scene.hpp>
#include <cs/gpu/shadows.hpp>
#include <cs/gpu/standard_tier.hpp>
#include <cs/world/compile.hpp>
#include <cs/world/world.hpp>

#include <catch2/catch_test_macros.hpp>

#include <glm/geometric.hpp>
#include <glm/vec2.hpp>
#include <glm/vec3.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <iostream>
#include <memory>
#include <numbers>
#include <optional>
#include <span>
#include <thread>
#include <vector>

using glm::dvec2;
using glm::dvec3;

namespace engine = cs::engine;
namespace gpu = cs::gpu;
namespace world = cs::world;

namespace {

// ADR 0002's tolerance for the Standard tier's direct light against the engine, and the issue's:
// 2% in every cell.
constexpr double direct_tolerance = 0.02;

// Where the engine reads 0 (a point in the frame's shadow), a relative tolerance would ask the
// tier for exactly 0. The tier's filter weight is exactly 0 in an umbra, so it should be; this
// floor, a millionth of the lux at the chart's centre (about 1 mlx), only keeps a rounding in
// float from failing the comparison.
constexpr double zero_floor_fraction = 1e-6;

// Criterion 1: the target of milestone 1's exit criterion 7, which shadows bring the tier to.
constexpr double flip_target = 0.05;

// The image the tier renders to read one point: odd sides, so that the centre pixel's ray is the
// camera's forward, through the point (standard_tier.hpp's camera convention), and a narrow field
// of view, so that its pixels are small on the face. A rasteriser snaps vertices to a fraction of
// a pixel (1/256 on some drivers) and interpolates the point between them: with the viewpoint's
// 50 degrees over 9 pixels, a pixel is 0.3 m wide 3 m away and the point the centre pixel reads
// can be a millimetre off, which moves the lux by tenths of a percent where it changes fast.
// Half a degree makes the pixel 3 mm wide.
constexpr int probe_size = 9;
constexpr double probe_fov_rad = 0.5 * std::numbers::pi / 180.0;

std::filesystem::path skeleton_folder() {
    return std::filesystem::path(CS_SOURCE_DIR) / "tests" / "scenes" / "skeleton";
}

world::World skeleton_world() {
    const cs::doc::Document document = cs::doc::load_project_folder(skeleton_folder());
    world::World w = world::compile(document);
    REQUIRE(w.problems.empty());
    REQUIRE(w.exhibits.size() == 1);
    REQUIRE(w.lights.size() == 1);
    REQUIRE(w.cameras.size() == 1);
    return w;
}

cs::ThreadPool& shared_pool() {
    static cs::ThreadPool pool(std::max<std::size_t>(1, std::thread::hardware_concurrency()));
    return pool;
}

std::uint32_t max_image_dimension(const gpu::Device& device) {
    VkPhysicalDeviceProperties properties{};
    vkGetPhysicalDeviceProperties(device.physical_device(), &properties);
    return properties.limits.maxImageDimension2D;
}

// The lights as the tier places them in its atlas: make_light_table's, with the shadow fields
// of the layout the tier uses (shadow_layout for the device's maxImageDimension2D).
struct ShadowedLights {
    gpu::ShadowLayout layout;
    std::vector<gpu::LightData> lights;
};

ShadowedLights shadowed_lights(const gpu::Device& device, const world::World& w) {
    ShadowedLights result;
    result.layout = gpu::shadow_layout(w.lights.size(), max_image_dimension(device));
    result.lights = gpu::make_light_table(w.lights).lights;
    gpu::assign_shadow_maps(result.lights, result.layout);
    return result;
}

// The viewpoint, aimed at a point and narrowed to the probe's field of view.
world::Camera aimed_at(const world::Camera& viewpoint, dvec3 point_m) {
    world::Camera camera = viewpoint;
    camera.forward = glm::normalize(point_m - camera.position_m);
    camera.up = {0.0, 0.0, 1.0};
    camera.vertical_fov_rad = probe_fov_rad;
    return camera;
}

// The tier's illuminance at a point it sees: the centre pixel of an odd-sized image aimed at it.
double tier_lux_at(const gpu::StandardTier& tier, const world::Camera& viewpoint, dvec3 point_m) {
    const gpu::StandardImages images = tier.render(aimed_at(viewpoint, point_m));
    return images.illuminance_lux.at(static_cast<std::size_t>(probe_size / 2) * probe_size +
                                     probe_size / 2);
}

// Whether the viewpoint sees the point on the chart's painting, nothing in front of it: the
// engine's first hit along the ray is the painting, within 1 mm of the point.
bool sees_on_painting(const engine::Scene& scene, const world::World& w,
                      const world::Camera& viewpoint, dvec3 point_m) {
    const dvec3 direction = glm::normalize(point_m - viewpoint.position_m);
    const std::optional<engine::Hit> hit = scene.intersect(viewpoint.position_m, direction);
    return hit && hit->instance == w.exhibits.front().painting_instance &&
           glm::length(hit->position_m - point_m) < 1e-3;
}

// Whether a point of the chart's face lies within shadow_footprint_m of a shadow's edge, as the
// engine has the edge: for some light, the engine's visibility (engine::light_visible) at the
// point differs from its visibility somewhere in the disc of that radius round it in the face's
// plane, sampled at the points of a 9 x 9 grid a quarter of the radius apart that lie in the
// disc. The filter moves an edge by at most the footprint (shadows.hpp), so a point whose disc
// agrees with it is lit, or shadowed, alike in both. A shadow, or a gap between shadows,
// narrower than a quarter of the footprint (2 mm on the chart) could slip between the samples;
// the skeleton has none. A light behind the face or along it (an infinite footprint) lights the
// point in neither.
bool near_shadow_edge(const engine::Scene& scene, const world::World& w,
                      const ShadowedLights& shadowed, dvec3 point_m) {
    const world::Exhibit& chart = w.exhibits.front();
    for (std::size_t i = 0; i < w.lights.size(); ++i) {
        const dvec3 light_m = w.lights[i].luminaire.position_m();
        const double footprint = gpu::shadow_footprint_m(shadowed.lights[i], shadowed.layout,
                                                         point_m, chart.face_normal);
        if (!std::isfinite(footprint)) {
            continue;
        }
        const bool centre = engine::light_visible(scene, point_m, chart.face_normal, light_m);
        for (int a = -4; a <= 4; ++a) {
            for (int b = -4; b <= 4; ++b) {
                if (a * a + b * b > 16 || (a == 0 && b == 0)) {
                    continue;
                }
                const dvec3 q = point_m + 0.25 * footprint *
                                              (static_cast<double>(a) * chart.face_u +
                                               static_cast<double>(b) * chart.face_v);
                if (engine::light_visible(scene, q, chart.face_normal, light_m) != centre) {
                    return true;
                }
            }
        }
    }
    return false;
}

// Within ADR 0002's 2% of the engine, or both (nearly) 0 where the engine's point is shadowed.
bool agrees(double tier, double engine_lux, double floor_lux) {
    return std::abs(tier - engine_lux) <= direct_tolerance * engine_lux + floor_lux;
}

} // namespace

TEST_CASE("shadows vs engine: over the 5 x 5 grid on the skeleton's chart, the Standard tier's "
          "illuminance is within 2% of engine::direct_lux in every cell away from the frame's "
          "shadow edge",
          "[integration][gpu][accuracy]") {
    // Criterion 3. Cells within shadow_footprint_m of the frame's shadow edge are excluded, the
    // rule the pull request adds to ADR 0002; the rest must agree to 2%. By the skeleton's
    // geometry (test_skeleton_work_lux.cpp) no grid point is shadowed, and the top row lies some
    // 3 cm below the frame's shadow edge, three footprints (about 1 cm there), so all 25 are
    // expected to be compared; at least 20 must be.
    const world::World w = skeleton_world();
    const world::Exhibit& chart = w.exhibits.front();
    const world::Camera& viewpoint = w.cameras.front();
    const engine::Scene engine_scene(w);

    const std::unique_ptr<gpu::Device> device = gpu::test::make_device();
    const ShadowedLights shadowed = shadowed_lights(*device, w);
    const gpu::Scene scene(*device, w, gpu::project_texture_loader(skeleton_folder() / "assets"));
    CHECK(scene.problems().empty());
    const gpu::StandardTier tier(*device, scene, w.lights, probe_size, probe_size);

    const double floor_lux =
        zero_floor_fraction *
        engine::direct_lux(engine_scene, chart.face_centre_m, chart.face_normal);
    const std::array<dvec2, engine::work_lux_grid_points> cells = engine::work_lux_points(chart);
    int compared = 0;
    int excluded = 0;
    double worst = 0.0;
    for (std::size_t k = 0; k < cells.size(); ++k) {
        const dvec3 point = chart.face_point(cells[k]);
        INFO("cell " << k << " at (" << cells[k].x << ", " << cells[k].y << ") on the face");
        // The tier reads the point the probe's centre pixel sees, so the viewpoint must see it.
        CHECK(sees_on_painting(engine_scene, w, viewpoint, point));
        if (near_shadow_edge(engine_scene, w, shadowed, point)) {
            ++excluded;
            continue;
        }
        const double expected = engine::direct_lux(engine_scene, point, chart.face_normal);
        const double lux = tier_lux_at(tier, viewpoint, point);
        INFO("Standard tier " << lux << " lux, engine " << expected << " lux");
        CHECK(agrees(lux, expected, floor_lux));
        if (expected > 0.0) {
            worst = std::max(worst, std::abs(lux / expected - 1.0));
        }
        ++compared;
    }
    std::cout << "Shadows vs engine, the chart's 5 x 5 grid: " << compared << " cells compared, "
              << excluded << " excluded near the frame's shadow edge; worst " << 100.0 * worst
              << "% from the engine\n";
    CHECK(compared >= 20);
    CHECK(compared + excluded == static_cast<int>(engine::work_lux_grid_points));
}

TEST_CASE("shadows vs engine: across the frame's shadow on the skeleton's chart, the Standard "
          "tier reads the engine's direct lux, 0 in the shadow, outside its footprint of the edge",
          "[integration][gpu][accuracy]") {
    // The grid stays clear of the frame's shadow, so this compares the shadow itself, by the same
    // rule: points every 5 mm up three vertical lines of the face (u = -0.2, 0 and 0.2 m), from
    // 0.300 m above the centre to 0.445 m, just inside the sight opening's top (0.455 m), each line
    // a third of the step higher than the one before, so that together they cross the shadow's
    // edge every 1.7 mm, less than the footprint (about 1 cm there). The top
    // rail of the frame shadows the work's top from about 0.39 m up (the spot is 1.06 m out from
    // the face and 2 m above the chart's centre, the rail a few centimetres in front of the
    // face). Points the viewpoint does not see on the painting (under the rail, as seen from
    // 1.6 m) are skipped, as the tier could not read them.
    const world::World w = skeleton_world();
    const world::Exhibit& chart = w.exhibits.front();
    const world::Camera& viewpoint = w.cameras.front();
    const engine::Scene engine_scene(w);

    const std::unique_ptr<gpu::Device> device = gpu::test::make_device();
    const ShadowedLights shadowed = shadowed_lights(*device, w);
    const gpu::Scene scene(*device, w, gpu::project_texture_loader(skeleton_folder() / "assets"));
    const gpu::StandardTier tier(*device, scene, w.lights, probe_size, probe_size);

    const double floor_lux =
        zero_floor_fraction *
        engine::direct_lux(engine_scene, chart.face_centre_m, chart.face_normal);
    int lit = 0;
    int shadowed_points = 0;
    int excluded = 0;
    int unseen = 0;
    const std::array<double, 3> lines{-0.2, 0.0, 0.2};
    for (std::size_t line = 0; line < lines.size(); ++line) {
        const double u = lines[line];
        for (int step = 0; step <= 29; ++step) {
            const double v = 0.300 + 0.005 * (step + static_cast<double>(line) / 3.0);
            const dvec3 point = chart.face_point({u, v});
            INFO("point (" << u << ", " << v << ") on the face");
            if (!sees_on_painting(engine_scene, w, viewpoint, point)) {
                ++unseen;
                continue;
            }
            if (near_shadow_edge(engine_scene, w, shadowed, point)) {
                ++excluded;
                continue;
            }
            const double expected = engine::direct_lux(engine_scene, point, chart.face_normal);
            const double lux = tier_lux_at(tier, viewpoint, point);
            INFO("Standard tier " << lux << " lux, engine " << expected << " lux");
            CHECK(agrees(lux, expected, floor_lux));
            if (expected > 0.0) {
                ++lit;
            } else {
                ++shadowed_points;
            }
        }
    }
    std::cout << "Shadows vs engine, across the frame's shadow: " << lit << " lit and "
              << shadowed_points << " shadowed points compared, " << excluded
              << " excluded near the edge, " << unseen << " not seen from the viewpoint\n";
    // Both sides of the edge are compared, or the test proves nothing about the shadow.
    CHECK(lit >= 10);
    CHECK(shadowed_points >= 5);
}

TEST_CASE("shadows vs engine: the skeleton from its viewpoint at 256 x 144 is within a mean FLIP "
          "of 0.05 of the engine's direct-only render",
          "[integration][gpu][accuracy]") {
    // Criterion 1, against what `cs-render tests/scenes/skeleton --tier path --direct-only
    // --size 256x144 --spp 64 --seed 1` renders (apps/cs-render/common.cpp: the project's
    // photographs, its first viewpoint, direct_only). The path tracer's image is the same, bit
    // for bit, whatever the pool's thread count (path_tracer.hpp). M1-29 measured 0.072 without
    // shadows, 0.035 of it the frame's shadow (tests/golden/README.md).
    const world::World w = skeleton_world();
    const world::Camera& camera = w.cameras.front();
    constexpr int width = 256;
    constexpr int height = 144;

    const engine::LoadedTextures textures = engine::load_textures(w, skeleton_folder() / "assets");
    REQUIRE(textures.problems.empty());
    const engine::Scene engine_scene(w);
    engine::RenderOptions options;
    options.width = width;
    options.height = height;
    options.samples_per_pixel = 64;
    options.seed = 1;
    options.direct_only = true;
    options.pool = &shared_pool();
    options.textures = &textures.textures;
    const cs::Image reference = engine::render(engine_scene, camera, options);

    const std::unique_ptr<gpu::Device> device = gpu::test::make_device();
    const gpu::Scene scene(*device, w, gpu::project_texture_loader(skeleton_folder() / "assets"));
    CHECK(scene.problems().empty());
    const gpu::StandardTier tier(*device, scene, w.lights, width, height);
    const gpu::StandardImages images = tier.render(camera);
    REQUIRE(images.radiance.width() == width);
    REQUIRE(images.radiance.height() == height);

    const cs::ImageComparison comparison = cs::compare(reference, images.radiance);

    // The pictures for the pull request, at the viewpoint's exposure as cs-render writes them,
    // and FLIP's heat map: the build tree's standard-out/.
    const std::filesystem::path out = std::filesystem::current_path() / "standard-out";
    std::filesystem::create_directories(out);
    const double ev100 = camera.ev100.value_or(8.0);
    cs::write_png(images.radiance, out / "shadows-skeleton-standard-256x144.png", ev100);
    cs::write_png(reference, out / "shadows-skeleton-path-direct-256x144.png", ev100);
    cs::write_exr(images.radiance, out / "shadows-skeleton-standard-256x144.exr");
    cs::write_exr(reference, out / "shadows-skeleton-path-direct-256x144.exr");
    cs::write_display_png(cs::flip_heat_map(reference, images.radiance),
                          out / "shadows-skeleton-flip-256x144.png");
    std::cout << "Standard tier against the engine's direct-only render of the skeleton: mean FLIP "
              << comparison.mean_flip << ", mean absolute error " << comparison.mean_absolute_error
              << " nits; images in " << out.string() << '\n';

    INFO("mean FLIP " << comparison.mean_flip << " (target " << flip_target << ")");
    CHECK(comparison.mean_flip <= flip_target);
}
