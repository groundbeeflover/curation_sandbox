// SPDX-License-Identifier: Apache-2.0

// Spotlight shadow maps, cached while lights are still (shadows.hpp, issue #97, M2-26):
//
// - the atlas's layout (shadow_layout) and each light's place in it (assign_shadow_maps), with
//   the texel and footprint sizes the accuracy tests exclude around a shadow's edge;
// - caching, counted (acceptance criterion 2): a light's map renders again only when the light,
//   or the geometry in its frustum, changes;
// - a shadow cast, against the analytic answer: 0 lux deep in the umbra of an opaque square,
//   I cos / d^2 outside it, a filtered edge in between (percentage-closer filtering, criterion
//   2), and no self-shadowing (acne) on a plane lit at a steep incidence.
//
// The skeleton against the engine (criteria 1 and 3) is in
// tests/integration/test_shadows_vs_engine.cpp, as gpu may depend on neither doc nor engine.
//
// Written from the issue, its comments and the public headers (test-author), without the
// implementation. Every test that needs a device starts with make_device() (gpu_test.hpp): without
// a Vulkan device it skips, and with CS_REQUIRE_GPU=1 it fails. The harness (main.cpp) fails the
// running test on any validation warning or error. Scenes, atlases and tiers are declared after
// the device, so they are destroyed before it.

#include "gpu_test.hpp"

#include <cs/assets/texture.hpp>
#include <cs/geom/mesh.hpp>
#include <cs/gpu/device.hpp>
#include <cs/gpu/scene.hpp>
#include <cs/gpu/shadows.hpp>
#include <cs/gpu/standard_tier.hpp>
#include <cs/light/distribution.hpp>
#include <cs/light/luminaire.hpp>
#include <cs/world/ids.hpp>
#include <cs/world/world.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <glm/common.hpp>
#include <glm/geometric.hpp>
#include <glm/vec2.hpp>
#include <glm/vec3.hpp>
#include <glm/vec4.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <limits>
#include <memory>
#include <numbers>
#include <span>
#include <stdexcept>
#include <utility>
#include <vector>

using Catch::Matchers::WithinAbs;
using Catch::Matchers::WithinRel;
using cs::gpu::Device;
using cs::gpu::LightData;
using cs::gpu::LightTable;
using cs::gpu::Scene;
using cs::gpu::ShadowAtlas;
using cs::gpu::ShadowLayout;
using cs::gpu::StandardImages;
using cs::gpu::StandardTier;
using cs::gpu::test::Cleanup;
using cs::gpu::test::make_device;
using glm::dvec3;

namespace geom = cs::geom;
namespace light = cs::light;
namespace world = cs::world;

namespace {

constexpr double pi = std::numbers::pi;
constexpr double degrees = pi / 180.0;

// ---- Lights ------------------------------------------------------------------------------------

world::Light spot_light(dvec3 position_m, dvec3 aim_m,
                        std::shared_ptr<const light::GenericSpot> spot, double kelvin = 3000.0) {
    return world::Light{.entity = world::Id{},
                        .luminaire = light::Luminaire(position_m, aim_m, spot),
                        .spot = spot,
                        .colour_temperature_k = kelvin};
}

// The skeleton's spot: 800 lm, beam 15 and field 25 degrees. It stops emitting at 1.5 times the
// half field angle, 18.75 degrees (distribution.hpp).
std::shared_ptr<const light::GenericSpot> skeleton_spot() {
    return std::make_shared<const light::GenericSpot>(800.0, 15.0 * degrees, 25.0 * degrees);
}

// A uniform cone of the given full angle (beam = field): the same intensity everywhere inside
// it, and the Standard tier's profile table is exact for it (standard_tier.hpp), so the expected
// illuminance is I cos / d^2 with no table error.
std::shared_ptr<const light::GenericSpot> uniform_cone(double full_angle_rad,
                                                       double lumens = 1000.0) {
    return std::make_shared<const light::GenericSpot>(lumens, full_angle_rad, full_angle_rad);
}

// The angle from the light's axis to which its LightData says it emits: lit_end is
// sin(theta / 2) (standard_tier.hpp).
double lit_angle_rad(const LightData& data) {
    return 2.0 * std::asin(static_cast<double>(data.lit_end));
}

// The lights' table with their shadow fields assigned for the layout.
LightTable shadowed_table(std::span<const world::Light> lights, const ShadowLayout& layout) {
    LightTable table = cs::gpu::make_light_table(lights);
    cs::gpu::assign_shadow_maps(table.lights, layout);
    return table;
}

// ---- Meshes and worlds -------------------------------------------------------------------------

// A rectangle in the plane z = height_m, centred on (cx, cy), facing +z: two triangles.
geom::Mesh floor_mesh(double cx, double cy, double half_x, double half_y, double height_m = 0.0) {
    geom::Mesh mesh;
    mesh.positions = {{cx - half_x, cy - half_y, height_m},
                      {cx + half_x, cy - half_y, height_m},
                      {cx + half_x, cy + half_y, height_m},
                      {cx - half_x, cy + half_y, height_m}};
    mesh.normals.assign(4, dvec3(0.0, 0.0, 1.0));
    mesh.uvs = {{0.0, 1.0}, {1.0, 1.0}, {1.0, 0.0}, {0.0, 0.0}};
    mesh.indices = {0, 1, 2, 0, 2, 3};
    return mesh;
}

world::Instance instance(std::uint32_t mesh, std::uint32_t material, dvec3 offset_m = dvec3(0.0)) {
    world::Instance result;
    result.mesh = mesh;
    result.material = material;
    result.transform[3] = glm::dvec4(offset_m, 1.0); // a translation
    return result;
}

// A loader for worlds without images: any call fails the test.
cs::gpu::TextureLoader no_loader() {
    return [](const world::AssetRef& ref) -> cs::assets::Texture {
        FAIL_CHECK("the loader was called for " << ref.sha256 << ", in a world without images");
        throw std::runtime_error("unexpected load");
    };
}

// ---- Cameras -----------------------------------------------------------------------------------

// An orthographic camera at height_m above (cx, cy), looking straight down, x to the right of the
// image and y up it, seeing extent_m vertically. It sees from its own plane down, so anything
// above height_m (an occluder between it and a light) is not in the picture.
world::Camera looking_down(double cx, double cy, double height_m, double extent_m) {
    world::Camera camera;
    camera.projection = world::Projection::orthographic;
    camera.position_m = {cx, cy, height_m};
    camera.forward = {0.0, 0.0, -1.0};
    camera.up = {0.0, 1.0, 0.0};
    camera.vertical_extent_m = extent_m;
    return camera;
}

// The point of the plane z = 0 that pixel (x, y) of a width x height image of that camera sees,
// by the camera convention of standard_tier.hpp (the engine's).
dvec3 floor_point(const world::Camera& camera, int width, int height, int x, int y) {
    const double half_height = 0.5 * camera.vertical_extent_m;
    const double half_width = half_height * width / height;
    const double sx = (2.0 * (x + 0.5) / width - 1.0) * half_width;
    const double sy = (1.0 - 2.0 * (y + 0.5) / height) * half_height;
    return {camera.position_m.x + sx, camera.position_m.y + sy, 0.0};
}

float lux_at(const StandardImages& images, int x, int y) {
    return images.illuminance_lux.at(static_cast<std::size_t>(y) * images.radiance.width() + x);
}

// I cos / d^2 at a point of the floor (normal +z) from a light, nothing in the way: what the
// tier's illuminance must read where nothing shadows the point.
double unshadowed_floor_lux(const world::Light& l, dvec3 point_m) {
    const dvec3 to_light = l.luminaire.position_m() - point_m;
    const double d = glm::length(to_light);
    return l.luminaire.intensity_cd_towards(point_m) * (to_light.z / d) / (d * d);
}

// ---- Submitting --------------------------------------------------------------------------------

std::uint32_t max_image_dimension(const Device& gpu) {
    VkPhysicalDeviceProperties properties{};
    vkGetPhysicalDeviceProperties(gpu.physical_device(), &properties);
    return properties.limits.maxImageDimension2D;
}

// Records commands with `record` into a one-time command buffer and, when `run`, submits it to
// the device's queue and waits for it; then frees the pool and fence, the commands unrun when not.
void record_commands(const Device& gpu, bool run,
                     const std::function<void(VkCommandBuffer)>& record) {
    const VkDevice device = gpu.device();
    VkCommandPool pool = VK_NULL_HANDLE;
    VkFence fence = VK_NULL_HANDLE;
    const Cleanup cleanup([&] {
        vkDestroyFence(device, fence, nullptr);
        vkDestroyCommandPool(device, pool, nullptr);
    });
    VkCommandPoolCreateInfo pool_info{};
    pool_info.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO;
    pool_info.queueFamilyIndex = gpu.queue_family();
    REQUIRE(vkCreateCommandPool(device, &pool_info, nullptr, &pool) == VK_SUCCESS);
    VkCommandBufferAllocateInfo command_info{};
    command_info.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
    command_info.commandPool = pool;
    command_info.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
    command_info.commandBufferCount = 1;
    VkCommandBuffer commands = VK_NULL_HANDLE;
    REQUIRE(vkAllocateCommandBuffers(device, &command_info, &commands) == VK_SUCCESS);
    VkFenceCreateInfo fence_info{};
    fence_info.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO;
    REQUIRE(vkCreateFence(device, &fence_info, nullptr, &fence) == VK_SUCCESS);

    VkCommandBufferBeginInfo begin{};
    begin.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
    begin.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    REQUIRE(vkBeginCommandBuffer(commands, &begin) == VK_SUCCESS);
    record(commands);
    REQUIRE(vkEndCommandBuffer(commands) == VK_SUCCESS);
    if (!run)
        return;

    VkCommandBufferSubmitInfo command_submit{};
    command_submit.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_SUBMIT_INFO;
    command_submit.commandBuffer = commands;
    VkSubmitInfo2 submit{};
    submit.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO_2;
    submit.commandBufferInfoCount = 1;
    submit.pCommandBufferInfos = &command_submit;
    REQUIRE(vkQueueSubmit2(gpu.queue(), 1, &submit, fence) == VK_SUCCESS);
    REQUIRE(vkWaitForFences(device, 1, &fence, VK_TRUE, 60'000'000'000ull) == VK_SUCCESS);
}

void submit_and_wait(const Device& gpu, const std::function<void(VkCommandBuffer)>& record) {
    record_commands(gpu, true, record);
}

// Records commands and drops them, as a frame whose submission failed.
void record_and_drop(const Device& gpu, const std::function<void(VkCommandBuffer)>& record) {
    record_commands(gpu, false, record);
}

// Command buffers submitted one after another without waiting for any of them, as the viewport's
// frames in flight are: wait() then waits for all of them. Synchronisation validation (on in the
// tests' devices) checks the barriers between the submissions.
class InFlight {
  public:
    explicit InFlight(const Device& gpu) : gpu_(&gpu) {
        VkCommandPoolCreateInfo pool_info{};
        pool_info.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO;
        pool_info.queueFamilyIndex = gpu.queue_family();
        REQUIRE(vkCreateCommandPool(gpu.device(), &pool_info, nullptr, &pool_) == VK_SUCCESS);
    }
    ~InFlight() {
        wait();
        vkDestroyCommandPool(gpu_->device(), pool_, nullptr);
    }
    InFlight(const InFlight&) = delete;
    InFlight& operator=(const InFlight&) = delete;

    // Records one command buffer and submits it, without waiting.
    void submit(const std::function<void(VkCommandBuffer)>& record) {
        VkCommandBufferAllocateInfo command_info{};
        command_info.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
        command_info.commandPool = pool_;
        command_info.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
        command_info.commandBufferCount = 1;
        VkCommandBuffer commands = VK_NULL_HANDLE;
        REQUIRE(vkAllocateCommandBuffers(gpu_->device(), &command_info, &commands) == VK_SUCCESS);
        VkCommandBufferBeginInfo begin{};
        begin.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
        begin.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
        REQUIRE(vkBeginCommandBuffer(commands, &begin) == VK_SUCCESS);
        record(commands);
        REQUIRE(vkEndCommandBuffer(commands) == VK_SUCCESS);
        VkCommandBufferSubmitInfo command_submit{};
        command_submit.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_SUBMIT_INFO;
        command_submit.commandBuffer = commands;
        VkSubmitInfo2 submit_info{};
        submit_info.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO_2;
        submit_info.commandBufferInfoCount = 1;
        submit_info.pCommandBufferInfos = &command_submit;
        REQUIRE(vkQueueSubmit2(gpu_->queue(), 1, &submit_info, VK_NULL_HANDLE) == VK_SUCCESS);
    }

    void wait() { REQUIRE(vkQueueWaitIdle(gpu_->queue()) == VK_SUCCESS); }

  private:
    const Device* gpu_;
    VkCommandPool pool_ = VK_NULL_HANDLE;
};

// Records the atlas's out-of-date maps, submits them and waits: how many it rendered.
std::size_t record_atlas(const Device& gpu, ShadowAtlas& atlas) {
    std::size_t rendered = 0;
    submit_and_wait(gpu, [&](VkCommandBuffer commands) { rendered = atlas.record(commands); });
    return rendered;
}

// ---- Two spots over a floor, each with an occluder of its own ----------------------------------
//
// Two skeleton spots 3 m above a 20 x 20 m floor, at x = -2 and x = +2, aimed straight down, each
// over a 0.2 m square at z = 1. A map's half-angle is the spot's lit angle, 18.75 degrees, widened
// by a few texels (shadows.hpp): tan 18.75 = 0.34, so even widened to 25 degrees (tan 0.47) a
// frustum reaches 1.4 m from its axis at the floor and 0.94 m at z = 1. The frustums are
// therefore disjoint above the floor: light 0's spans x < -0.6 there, light 1's x > 0.6. Each
// occluder is in its own light's frustum only (the other's axis is 4 m away, 2 m below: 63
// degrees off it). The floor is in both, and stays the same throughout.

constexpr dvec3 light0_m{-2.0, 0.0, 3.0};
constexpr dvec3 light1_m{2.0, 0.0, 3.0};

std::vector<world::Light> two_spots(dvec3 light1_position_m = light1_m) {
    const auto spot = skeleton_spot();
    return {spot_light(light0_m, {light0_m.x, light0_m.y, 0.0}, spot),
            spot_light(light1_position_m, {light1_position_m.x, light1_position_m.y, 0.0}, spot)};
}

struct TwoSpotsChange {
    dvec3 occluder0_offset_m{0.0}; // light 0's occluder's instance moved by this
    double occluder0_half_m = 0.1; // light 0's occluder's mesh: its half-width (same counts)
    bool extra = false;            // an extra mesh and instance, appended after the others
    dvec3 extra_centre_m{0.0};     // where the extra 0.1 m square is
};

// Meshes: 0 the floor, 1 light 0's occluder, 2 light 1's occluder (and 3 the extra square).
// Instances in the same order. One material.
world::World two_spots_world(const TwoSpotsChange& change = {},
                             std::vector<world::Light> lights = two_spots()) {
    world::World w;
    w.meshes = {
        floor_mesh(0.0, 0.0, 10.0, 10.0),
        floor_mesh(light0_m.x, light0_m.y, change.occluder0_half_m, change.occluder0_half_m, 1.0),
        floor_mesh(light1_m.x, light1_m.y, 0.1, 0.1, 1.0)};
    w.materials = {world::LambertMaterial{dvec3(0.8)}};
    w.instances = {instance(0, 0), instance(1, 0, change.occluder0_offset_m), instance(2, 0)};
    if (change.extra) {
        w.meshes.push_back(floor_mesh(change.extra_centre_m.x, change.extra_centre_m.y, 0.05, 0.05,
                                      change.extra_centre_m.z));
        w.instances.push_back(instance(3, 0));
    }
    w.lights = std::move(lights);
    return w;
}

} // namespace

// ---- The atlas's layout ------------------------------------------------------------------------

TEST_CASE("shadows: shadow_layout gives one 1024-texel tile per light while ceil(sqrt(n)) "
          "columns of them fit in 8192 texels",
          "[gpu][shadows]") {
    // The design comment: a square grid of square tiles, 1024 texels a light, columns =
    // ceil(sqrt(n)). 16384 is a common maxImageDimension2D, above the 8192 cap.
    struct Case {
        std::size_t lights;
        std::uint32_t columns;
    };
    for (const Case c : {Case{1, 1}, Case{2, 2}, Case{4, 2}, Case{5, 3}, Case{9, 3}, Case{10, 4},
                         Case{40, 7}, Case{64, 8}}) {
        INFO(c.lights << " lights");
        const ShadowLayout layout = cs::gpu::shadow_layout(c.lights, 16384);
        CHECK(layout.columns == c.columns);
        CHECK(layout.tile_texels == cs::gpu::max_shadow_tile_texels);
        CHECK(layout.atlas_texels == c.columns * cs::gpu::max_shadow_tile_texels);
    }
    // 40 lights (the benchmark gallery): 7 x 7 tiles of 1024, a 7168-texel atlas, on a device
    // whose limit is 8192 too.
    CHECK(cs::gpu::shadow_layout(40, 8192) == ShadowLayout{7, 1024, 7168});
    // One light on the smallest device Vulkan allows (4096) still gets a full tile.
    CHECK(cs::gpu::shadow_layout(1, 4096) == ShadowLayout{1, 1024, 1024});
}

TEST_CASE("shadows: with more lights than fit, shadow_layout shrinks the tiles to fit 8192 "
          "texels and the device's limit, down to 64 texels, and refuses below that",
          "[gpu][shadows]") {
    // Whether a shrunk tile is the largest whole number that fits or the largest power of two
    // is not specified, so the checks hold for both: the atlas fits the limit, and a tile twice
    // as large would not (a tile wastes less than half of what the limit allows).
    struct Case {
        std::size_t lights;
        std::uint32_t max_image_dimension;
        std::uint32_t columns;
        std::uint32_t limit; // min(8192, the device's)
    };
    for (const Case c :
         {Case{100, 16384, 10, 8192}, Case{40, 4096, 7, 4096}, Case{17, 4096, 5, 4096},
          Case{1024, 16384, 32, 8192}, Case{1024, 4096, 32, 4096}, Case{4096, 4096, 64, 4096},
          Case{16384, 8192, 128, 8192}}) {
        INFO(c.lights << " lights, maxImageDimension2D " << c.max_image_dimension);
        const ShadowLayout layout = cs::gpu::shadow_layout(c.lights, c.max_image_dimension);
        CHECK(layout.columns == c.columns);
        CHECK(layout.atlas_texels == layout.columns * layout.tile_texels);
        CHECK(layout.atlas_texels <= c.limit);
        CHECK(layout.tile_texels <= cs::gpu::max_shadow_tile_texels);
        CHECK(layout.tile_texels >= cs::gpu::min_shadow_tile_texels);
        CHECK(2 * layout.tile_texels * layout.columns > c.limit);
    }
    // At exactly 64 texels a tile: 4096 lights in 64 x 64 tiles of 64 on a 4096 device.
    CHECK(cs::gpu::shadow_layout(4096, 4096) == ShadowLayout{64, 64, 4096});

    // One light more needs 65 columns: 4096 / 65 = 63 texels, below the minimum.
    CHECK_THROWS_AS(cs::gpu::shadow_layout(4097, 4096), std::invalid_argument);
    // 8192 / 129 = 63.5.
    CHECK_THROWS_AS(cs::gpu::shadow_layout(16385, 8192), std::invalid_argument);
    CHECK_THROWS_AS(cs::gpu::shadow_layout(16385, 16384), std::invalid_argument);
}

TEST_CASE("shadows: with no lights, shadow_layout has no atlas", "[gpu][shadows]") {
    const ShadowLayout layout = cs::gpu::shadow_layout(0, 16384);
    CHECK(layout.atlas_texels == 0);
    CHECK(layout.columns == 0); // ceil(sqrt(0))
}

// ---- Each light's place in the atlas -----------------------------------------------------------

TEST_CASE("shadows: assign_shadow_maps puts light k in tile k, row by row from the top left, "
          "and leaves the other fields alone",
          "[gpu][shadows]") {
    // Seven lights in a 3 x 3 grid: tile k is column k % 3, row k / 3, and its centre in atlas uv
    // is ((column + 0.5) / 3, (row + 0.5) / 3), v down from the top.
    std::vector<world::Light> lights;
    for (int k = 0; k < 7; ++k) {
        const dvec3 position{0.5 * k, 1.0, 3.0};
        lights.push_back(spot_light(position, position + dvec3(0.1, 0.3, -1.0), skeleton_spot()));
    }
    const ShadowLayout layout = cs::gpu::shadow_layout(lights.size(), 16384);
    REQUIRE(layout.columns == 3);
    const LightTable plain = cs::gpu::make_light_table(lights);
    for (const LightData& data : plain.lights) {
        CHECK(data.shadow_scale == 0.0f); // make_light_table leaves them 0: no map
    }
    const LightTable table = shadowed_table(lights, layout);
    REQUIRE(table.lights.size() == 7);
    for (std::size_t k = 0; k < table.lights.size(); ++k) {
        INFO("light " << k);
        const LightData& data = table.lights[k];
        const double column = static_cast<double>(k % 3);
        const double row = static_cast<double>(k / 3);
        // Floats: within 1e-6 of a value of order 1.
        CHECK_THAT(data.shadow_centre.x, WithinAbs((column + 0.5) / 3.0, 1e-6));
        CHECK_THAT(data.shadow_centre.y, WithinAbs((row + 0.5) / 3.0, 1e-6));
        CHECK(data.shadow_scale > 0.0f);
        CHECK(data.shadow_extent > 0.0f);
        // Everything else as make_light_table made it.
        CHECK(data.position_m == plain.lights[k].position_m);
        CHECK(data.axis_x == plain.lights[k].axis_x);
        CHECK(data.axis_y == plain.lights[k].axis_y);
        CHECK(data.axis_z == plain.lights[k].axis_z);
        CHECK(data.peak_cd == plain.lights[k].peak_cd);
        CHECK(data.core_end == plain.lights[k].core_end);
        CHECK(data.lit_end == plain.lights[k].lit_end);
        CHECK(data.profile == plain.lights[k].profile);
        CHECK(data.colour == plain.lights[k].colour);
    }
}

TEST_CASE("shadows: a light's map covers its lit cone, at most 75 degrees, and every filtered "
          "lookup of a lit point stays inside its tile",
          "[gpu][shadows][accuracy]") {
    // The frustum's half-angle is the lit angle, at most max_shadow_half_angle_rad, widened for
    // the filter (shadows.hpp). In atlas uv, a point at |x / z| = t lands shadow_scale * t from
    // its tile's centre, the tile reaches 0.5 / columns from it and a texel is 1 / atlas_texels.
    // So:
    // - the map answers for the whole lit cone: shadow_extent >= tan(half-angle);
    // - the map stays in its tile: shadow_scale * shadow_extent <= 0.5 / columns;
    // - a lit point's filter stays in the tile: shadow_scale * tan(half-angle) plus its reach
    //   (shadow_filter_reach_texels, more than the 2.5 texels it reaches along an axis)
    //   <= 0.5 / columns;
    // - and the tile is not wasted: the lit cone spans at least half of it. The widening is a few
    //   texels; half the tile leaves room for one that widens the angle rather than its tangent
    //   (14.9 times more in tangent at 75 degrees) on the 256-texel half-tiles of 40 lights on a
    //   4096 device, and still fails a map that looked 75 degrees wide for every light (9% of
    //   the tile for the skeleton's spot).
    // Floats: 1e-6 relative.
    struct Case {
        const char* what;
        std::shared_ptr<const light::GenericSpot> spot;
        double expected_half_angle_rad;
    };
    const std::vector<Case> cases{
        {"the skeleton's 15/25 spot (cut-off 18.75 degrees)", skeleton_spot(), 18.75 * degrees},
        {"a uniform 60 degree cone", uniform_cone(60.0 * degrees), 30.0 * degrees},
        {"a 90/179 spot (cut-off 90 degrees): capped at 75",
         std::make_shared<const light::GenericSpot>(800.0, 90.0 * degrees, 179.0 * degrees),
         cs::gpu::max_shadow_half_angle_rad},
        {"an isotropic light (lit all round): capped at 75", uniform_cone(2.0 * pi),
         cs::gpu::max_shadow_half_angle_rad}};
    for (const std::size_t light_count : {std::size_t{1}, std::size_t{40}}) {
        for (const std::uint32_t device_limit : {16384u, 4096u}) {
            for (const Case& c : cases) {
                INFO(c.what << "; " << light_count << " lights, maxImageDimension2D "
                            << device_limit);
                // Light 0 is the one tested; the others only fill the atlas.
                std::vector<world::Light> lights(
                    light_count, spot_light({0.0, 0.0, 3.0}, {0.0, 0.0, 0.0}, skeleton_spot()));
                lights[0] = spot_light({1.0, 2.0, 3.0}, {1.4, 1.5, 0.2}, c.spot);
                const ShadowLayout layout = cs::gpu::shadow_layout(light_count, device_limit);
                const LightTable table = shadowed_table(lights, layout);
                const LightData& data = table.lights[0];

                const double half_angle =
                    std::min(lit_angle_rad(data), cs::gpu::max_shadow_half_angle_rad);
                // lit_end is just short of the cut-off (standard_tier.hpp).
                CHECK_THAT(half_angle, WithinAbs(c.expected_half_angle_rad, 1e-3 * degrees));
                const double t = std::tan(half_angle);
                const double half_tile = 0.5 / layout.columns;
                const double texel = 1.0 / layout.atlas_texels;
                const double scale = data.shadow_scale;
                const double extent = data.shadow_extent;
                INFO("shadow_extent " << extent << ", tan(half-angle) " << t << ", shadow_scale "
                                      << scale << ", tile half-width " << half_tile << " uv");
                CHECK(extent >= t * (1.0 - 1e-6));
                CHECK(scale * extent <= half_tile * (1.0 + 1e-6));
                CHECK(scale * t + cs::gpu::shadow_filter_reach_texels * texel <=
                      half_tile * (1.0 + 1e-6));
                CHECK(scale * t >= 0.5 * half_tile);
            }
        }
    }
}

TEST_CASE("shadows: assign_shadow_maps refuses a layout with fewer tiles than lights",
          "[gpu][shadows]") {
    std::vector<world::Light> lights(5,
                                     spot_light({0.0, 0.0, 3.0}, {0.0, 0.0, 0.0}, skeleton_spot()));
    LightTable table = cs::gpu::make_light_table(lights);
    // 2 x 2 = 4 tiles for 5 lights; 1 for 2; none for 1.
    CHECK_THROWS_AS(cs::gpu::assign_shadow_maps(table.lights, cs::gpu::shadow_layout(4, 16384)),
                    std::invalid_argument);
    CHECK_THROWS_AS(cs::gpu::assign_shadow_maps(std::span(table.lights).first(2),
                                                cs::gpu::shadow_layout(1, 16384)),
                    std::invalid_argument);
    CHECK_THROWS_AS(cs::gpu::assign_shadow_maps(std::span(table.lights).first(1),
                                                cs::gpu::shadow_layout(0, 16384)),
                    std::invalid_argument);
    // Enough tiles, if not one per light of the layout's own count: 4 lights in the 2 x 2 tiles
    // of the layout for 3; and no lights at all.
    CHECK_NOTHROW(cs::gpu::assign_shadow_maps(std::span(table.lights).first(4),
                                              cs::gpu::shadow_layout(3, 16384)));
    CHECK_NOTHROW(
        cs::gpu::assign_shadow_maps(std::span<LightData>(), cs::gpu::shadow_layout(0, 16384)));
}

TEST_CASE(
    "shadows: a texel of a light's map spans d / (shadow_scale * atlas_texels) metres at d "
    "along its axis, and the footprint is 2 sqrt(2) + 0.5 of them over the cosine of incidence",
    "[gpu][shadows][accuracy]") {
    // A texel is 1 / atlas_texels of atlas uv; uv moves shadow_scale per unit of x / z; so at
    // depth z = d along the axis it spans d / (shadow_scale * atlas_texels) metres across the beam.
    const auto cone = uniform_cone(60.0 * degrees);
    const world::Light lamp = spot_light({0.0, 0.0, 2.0}, {0.0, 0.0, 0.0}, cone);
    for (const std::size_t light_count : {std::size_t{1}, std::size_t{100}}) {
        INFO(light_count << " lights");
        std::vector<world::Light> lights(light_count, lamp);
        const ShadowLayout layout = cs::gpu::shadow_layout(light_count, 16384);
        const LightTable table = shadowed_table(lights, layout);
        const LightData& data = table.lights[0];
        const double per_metre = static_cast<double>(data.shadow_scale) * layout.atlas_texels;

        // 1e-5: the function may work from the float shadow_scale or from the double it was
        // rounded from, 6e-8 apart.
        for (const double d : {0.5, 2.0, 7.3}) {
            CHECK_THAT(cs::gpu::shadow_texel_m(data, layout, d), WithinRel(d / per_metre, 1e-5));
        }
        CHECK_THAT(cs::gpu::shadow_texel_m(data, layout, 0.0), WithinAbs(0.0, 1e-12));
        // One light, 1024 texels over tan 30 (plus the widening): about 2.3 mm at 2 m, and within
        // the bounds of the test above.
        if (light_count == 1) {
            CHECK(cs::gpu::shadow_texel_m(data, layout, 2.0) >
                  2.0 * std::tan(30.0 * degrees) / 512.0 * (1.0 - 1e-6));
            CHECK(cs::gpu::shadow_texel_m(data, layout, 2.0) <
                  2.0 * std::tan(30.0 * degrees) / (0.5 * 512.0));
        }

        // On the axis, 2 m below the light: the point's distance along the axis is 2 m, whichever
        // way the footprint measures it, so the expected values are exact.
        const dvec3 below{0.0, 0.0, 0.0};
        const double texel = cs::gpu::shadow_texel_m(data, layout, 2.0);
        // Facing the light: cos 1.
        CHECK_THAT(cs::gpu::shadow_footprint_m(data, layout, below, {0.0, 0.0, 1.0}),
                   WithinRel(cs::gpu::shadow_footprint_texels * texel, 1e-5));
        // Tilted 60 degrees from the direction to the light: cos 0.5, twice the footprint.
        CHECK_THAT(
            cs::gpu::shadow_footprint_m(data, layout, below,
                                        {std::sin(60.0 * degrees), 0.0, std::cos(60.0 * degrees)}),
            WithinRel(2.0 * cs::gpu::shadow_footprint_texels * texel, 1e-5));
        // 80 degrees: 1 / cos 80 = 5.76 times.
        CHECK_THAT(
            cs::gpu::shadow_footprint_m(data, layout, below,
                                        {0.0, std::sin(80.0 * degrees), std::cos(80.0 * degrees)}),
            WithinRel(cs::gpu::shadow_footprint_texels * texel / std::cos(80.0 * degrees), 1e-5));
        // The light along the surface, or behind it: infinite.
        const double along = cs::gpu::shadow_footprint_m(data, layout, below, {1.0, 0.0, 0.0});
        CHECK(std::isinf(along));
        CHECK(along > 0.0);
        const double behind = cs::gpu::shadow_footprint_m(data, layout, below, {0.0, 0.0, -1.0});
        CHECK(std::isinf(behind));
        CHECK(behind > 0.0);
    }
}

// ---- Caching, counted (criterion 2) ------------------------------------------------------------

TEST_CASE("shadows: every map starts out of date; the first record renders each light's map, "
          "and the next renders none while nothing changes",
          "[gpu][shadows]") {
    const std::unique_ptr<Device> gpu = make_device();
    const world::World w = two_spots_world();
    const Scene scene(*gpu, w, no_loader());
    const Scene rebuilt(*gpu, two_spots_world(), no_loader()); // the same world, built again
    const ShadowLayout layout = cs::gpu::shadow_layout(w.lights.size(), max_image_dimension(*gpu));
    // The atlas lays itself out and assigns the shadow fields, as shadowed_table does.
    LightTable table = cs::gpu::make_light_table(w.lights);
    ShadowAtlas atlas(*gpu, table.lights);
    CHECK(atlas.layout() == layout);
    {
        const LightTable expected = shadowed_table(w.lights, layout);
        for (std::size_t k = 0; k < table.lights.size(); ++k) {
            CHECK(table.lights[k].shadow_scale == expected.lights[k].shadow_scale);
            CHECK(table.lights[k].shadow_centre == expected.lights[k].shadow_centre);
            CHECK(table.lights[k].shadow_extent == expected.lights[k].shadow_extent);
        }
    }
    CHECK(atlas.light_count() == 2);
    CHECK(atlas.view() != VK_NULL_HANDLE);
    // One 32-bit depth texel per atlas texel, at least.
    CHECK(atlas.memory_bytes() >=
          VkDeviceSize{layout.atlas_texels} * layout.atlas_texels * sizeof(float));
    CHECK(atlas.out_of_date(0));
    CHECK(atlas.out_of_date(1));
    CHECK(atlas.maps_rendered() == 0);

    atlas.set_scene(scene);
    CHECK(record_atlas(*gpu, atlas) == 2);
    CHECK(atlas.maps_rendered() == 2);
    CHECK_FALSE(atlas.out_of_date(0));
    CHECK_FALSE(atlas.out_of_date(1));

    // Nothing changed: nothing to render, and the count stays.
    CHECK(record_atlas(*gpu, atlas) == 0);
    CHECK(atlas.maps_rendered() == 2);

    // The same lights again, byte for byte.
    atlas.set_lights(table.lights);
    CHECK_FALSE(atlas.out_of_date(0));
    CHECK_FALSE(atlas.out_of_date(1));
    CHECK(record_atlas(*gpu, atlas) == 0);

    // The same scene again, and the same world built into a new Scene.
    atlas.set_scene(scene);
    CHECK_FALSE(atlas.out_of_date(0));
    CHECK_FALSE(atlas.out_of_date(1));
    atlas.set_scene(rebuilt);
    CHECK_FALSE(atlas.out_of_date(0));
    CHECK_FALSE(atlas.out_of_date(1));
    CHECK(record_atlas(*gpu, atlas) == 0);
    CHECK(atlas.maps_rendered() == 2);
}

TEST_CASE("shadows: moving one light re-renders its map alone", "[gpu][shadows]") {
    const std::unique_ptr<Device> gpu = make_device();
    const world::World w = two_spots_world();
    const Scene scene(*gpu, w, no_loader());
    const ShadowLayout layout = cs::gpu::shadow_layout(w.lights.size(), max_image_dimension(*gpu));
    LightTable table = cs::gpu::make_light_table(w.lights);
    ShadowAtlas atlas(*gpu, table.lights);
    atlas.set_scene(scene);
    REQUIRE(record_atlas(*gpu, atlas) == 2);

    // Light 1 slides 0.5 m along x, still aimed straight down; its frustum stays clear of light
    // 0's (x > 1.1 above the floor).
    const std::vector<world::Light> moved = two_spots(light1_m + dvec3(0.5, 0.0, 0.0));
    atlas.set_lights(shadowed_table(moved, layout).lights);
    CHECK_FALSE(atlas.out_of_date(0));
    CHECK(atlas.out_of_date(1));
    CHECK(record_atlas(*gpu, atlas) == 1);
    CHECK(atlas.maps_rendered() == 3);
    CHECK_FALSE(atlas.out_of_date(1));
    CHECK(record_atlas(*gpu, atlas) == 0);

    // Dimmed to half: its LightData (peak_cd) differs, but not its place, axes or tile, so its
    // shadows are the same and its map stays up to date.
    std::vector<world::Light> dimmed = moved;
    const auto half =
        std::make_shared<const light::GenericSpot>(400.0, 15.0 * degrees, 25.0 * degrees);
    dimmed[1] = spot_light(moved[1].luminaire.position_m(),
                           moved[1].luminaire.position_m() - dvec3(0.0, 0.0, 3.0), half);
    atlas.set_lights(shadowed_table(dimmed, layout).lights);
    CHECK_FALSE(atlas.out_of_date(0));
    CHECK_FALSE(atlas.out_of_date(1));
    CHECK(record_atlas(*gpu, atlas) == 0);
    CHECK(atlas.maps_rendered() == 3);
}

TEST_CASE("shadows: a change to the geometry in one light's frustum re-renders that light's map "
          "alone; a change outside every frustum re-renders none",
          "[gpu][shadows]") {
    const std::unique_ptr<Device> gpu = make_device();
    const world::World w = two_spots_world();
    // Scenes before the atlas: it refers to the last one it was given, which must outlive it.
    const Scene scene(*gpu, w, no_loader());
    std::unique_ptr<Scene> changed;
    LightTable table = cs::gpu::make_light_table(w.lights);
    ShadowAtlas atlas(*gpu, table.lights);
    atlas.set_scene(scene);
    REQUIRE(record_atlas(*gpu, atlas) == 2);

    struct Expected {
        bool light0;
        bool light1;
    };
    Expected expected{false, false};
    SECTION("light 0's occluder moved 5 cm (its instance's transform)") {
        TwoSpotsChange change;
        change.occluder0_offset_m = {0.05, 0.0, 0.0};
        changed = std::make_unique<Scene>(*gpu, two_spots_world(change), no_loader());
        expected = {true, false};
    }
    SECTION("light 0's occluder's mesh made larger, with the same vertex and index counts") {
        TwoSpotsChange change;
        change.occluder0_half_m = 0.12;
        changed = std::make_unique<Scene>(*gpu, two_spots_world(change), no_loader());
        expected = {true, false};
    }
    SECTION("a square appended after everything else, outside both frustums") {
        // At (0, 3, 0.5): 2 m and 3 m from either axis, 2.5 m below the lights, 55 degrees and
        // more off both axes.
        TwoSpotsChange change;
        change.extra = true;
        change.extra_centre_m = {0.0, 3.0, 0.5};
        changed = std::make_unique<Scene>(*gpu, two_spots_world(change), no_loader());
        expected = {false, false};
    }
    SECTION("a square appended after everything else, in light 1's frustum") {
        // At (2.2, 0, 0.5): 0.2 m from light 1's axis, 2.5 m below it (4.6 degrees off).
        TwoSpotsChange change;
        change.extra = true;
        change.extra_centre_m = {2.2, 0.0, 0.5};
        changed = std::make_unique<Scene>(*gpu, two_spots_world(change), no_loader());
        expected = {false, true};
    }
    REQUIRE(changed != nullptr);
    atlas.set_scene(*changed);
    CHECK(atlas.out_of_date(0) == expected.light0);
    CHECK(atlas.out_of_date(1) == expected.light1);
    const std::size_t count = (expected.light0 ? 1 : 0) + (expected.light1 ? 1 : 0);
    CHECK(record_atlas(*gpu, atlas) == count);
    CHECK(atlas.maps_rendered() == 2 + count);
    CHECK(record_atlas(*gpu, atlas) == 0);
}

TEST_CASE("shadows: the first scene marks only the maps whose frustum holds something",
          "[gpu][shadows]") {
    // Light 1 aims straight up, at nothing: the floor is behind it. Its map was rendered empty
    // before any scene, and the scene puts nothing in its frustum, so it stays as it is.
    const std::unique_ptr<Device> gpu = make_device();
    std::vector<world::Light> lights = two_spots();
    lights[1] = spot_light(light1_m, light1_m + dvec3(0.0, 0.0, 5.0), skeleton_spot());
    const world::World w = two_spots_world({}, lights);
    const Scene scene(*gpu, w, no_loader());
    LightTable table = cs::gpu::make_light_table(w.lights);
    ShadowAtlas atlas(*gpu, table.lights);

    // Before any scene, every map renders empty.
    CHECK(record_atlas(*gpu, atlas) == 2);
    atlas.set_scene(scene);
    CHECK(atlas.out_of_date(0));
    CHECK_FALSE(atlas.out_of_date(1));
    CHECK(record_atlas(*gpu, atlas) == 1);
    CHECK(atlas.maps_rendered() == 3);
}

TEST_CASE("shadows: the atlas refuses another number of lights", "[gpu][shadows]") {
    const std::unique_ptr<Device> gpu = make_device();
    const world::World w = two_spots_world();
    const std::uint32_t limit = max_image_dimension(*gpu);
    const ShadowLayout layout = cs::gpu::shadow_layout(2, limit);
    LightTable table = cs::gpu::make_light_table(w.lights);
    ShadowAtlas atlas(*gpu, table.lights);
    CHECK(atlas.layout() == layout);
    CHECK_THROWS_AS(atlas.set_lights(std::span(table.lights).first(1)), std::invalid_argument);
    std::vector<LightData> three = table.lights;
    three.push_back(table.lights[0]);
    CHECK_THROWS_AS(atlas.set_lights(three), std::invalid_argument);
    // Still as it was.
    CHECK(atlas.light_count() == 2);
}

TEST_CASE("shadows: the atlas refuses lights whose shadow fields are not their tiles'",
          "[gpu][shadows]") {
    const std::unique_ptr<Device> gpu = make_device();
    const world::World w = two_spots_world();
    const Scene scene(*gpu, w, no_loader());
    LightTable table = cs::gpu::make_light_table(w.lights);
    ShadowAtlas atlas(*gpu, table.lights);
    atlas.set_scene(scene);
    CHECK(record_atlas(*gpu, atlas) == 2);

    // The fields a fresh table has (none), and light 1's tile given to light 0.
    const LightTable unassigned = cs::gpu::make_light_table(w.lights);
    CHECK_THROWS_AS(atlas.set_lights(unassigned.lights), std::invalid_argument);
    std::vector<LightData> swapped = table.lights;
    swapped[0].shadow_centre = table.lights[1].shadow_centre;
    CHECK_THROWS_AS(atlas.set_lights(swapped), std::invalid_argument);
    // Nothing changed: no map is out of date, and the fields the constructor gave are accepted.
    CHECK_FALSE(atlas.out_of_date(0));
    CHECK_FALSE(atlas.out_of_date(1));
    atlas.set_lights(table.lights);
    CHECK(record_atlas(*gpu, atlas) == 0);
}

TEST_CASE("shadows: the Standard tier renders each light's map in its first frame and never "
          "again",
          "[gpu][shadows][standard]") {
    const std::unique_ptr<Device> gpu = make_device();
    const world::World w = two_spots_world();
    const Scene scene(*gpu, w, no_loader());
    const StandardTier tier(*gpu, scene, w.lights, 33, 17);
    const world::Camera camera = looking_down(0.0, 0.0, 0.5, 4.0);
    CHECK(tier.shadow_maps_rendered() == 0);
    for (int frame = 1; frame <= 3; ++frame) {
        INFO("frame " << frame);
        (void)tier.render(camera);
        CHECK(tier.shadow_maps_rendered() == w.lights.size());
    }

    // Recorded frames too, two in one command buffer.
    submit_and_wait(*gpu, [&](VkCommandBuffer commands) {
        tier.record(commands, camera);
        tier.record(commands, camera);
    });
    CHECK(tier.shadow_maps_rendered() == w.lights.size());
}

TEST_CASE("shadows: invalidate marks every map out of date, and the next record renders them "
          "all",
          "[gpu][shadows]") {
    const std::unique_ptr<Device> gpu = make_device();
    const world::World w = two_spots_world();
    const Scene scene(*gpu, w, no_loader());
    LightTable table = cs::gpu::make_light_table(w.lights);
    ShadowAtlas atlas(*gpu, table.lights);
    atlas.set_scene(scene);
    CHECK(record_atlas(*gpu, atlas) == 2);
    CHECK(record_atlas(*gpu, atlas) == 0);

    atlas.invalidate();
    CHECK(atlas.out_of_date(0));
    CHECK(atlas.out_of_date(1));
    CHECK(record_atlas(*gpu, atlas) == 2);
    CHECK(atlas.maps_rendered() == 4);
    CHECK(record_atlas(*gpu, atlas) == 0);
}

namespace {

// Two spots seen from below their occluders, 6 m tall: both shadows in the picture.
constexpr int two_spots_width = 129;
constexpr int two_spots_height = 65;
world::Camera two_spots_camera() {
    return looking_down(0.0, 0.0, 0.5, 6.0);
}

// How many pixels see the floor within 8 cm of the centre of either occluder's shadow, and of
// those how many read light. Each occluder is a 0.2 m square 2 m above the floor and 2 m below
// its spot, so its umbra is a 0.3 m square: 8 cm from its centre is inside it by more than the
// filter's footprint (millimetres), so nothing there may read light; and a pixel is 9 cm, so at
// least one pixel of each is that near.
struct UmbraPixels {
    int seen = 0;
    int lit = 0;
};
UmbraPixels umbra_pixels(const StandardImages& images, const world::Camera& camera) {
    UmbraPixels result;
    for (int y = 0; y < two_spots_height; ++y) {
        for (int x = 0; x < two_spots_width; ++x) {
            const dvec3 p = floor_point(camera, two_spots_width, two_spots_height, x, y);
            for (const dvec3 light_m : {light0_m, light1_m}) {
                if (glm::length(glm::dvec2(p.x - light_m.x, p.y - light_m.y)) < 0.08) {
                    ++result.seen;
                    result.lit += lux_at(images, x, y) > 0.0f;
                }
            }
        }
    }
    return result;
}

} // namespace

TEST_CASE("shadows: a Standard tier whose first frame was dropped draws its shadows again after "
          "discard_shadows",
          "[gpu][shadows][standard]") {
    // Without discard_shadows, the tier would take the dropped frame's maps as rendered and read an
    // atlas that nothing ever wrote, in a layout it never entered: the validation layer fails
    // the test then.
    const std::unique_ptr<Device> gpu = make_device();
    const world::World w = two_spots_world();
    const Scene scene(*gpu, w, no_loader());
    const world::Camera camera = two_spots_camera();
    const StandardTier reference(*gpu, scene, w.lights, two_spots_width, two_spots_height);
    const StandardImages expected = reference.render(camera);
    const UmbraPixels umbra = umbra_pixels(expected, camera);
    REQUIRE(umbra.seen >= 2);
    CHECK(umbra.lit == 0);

    StandardTier tier(*gpu, scene, w.lights, two_spots_width, two_spots_height);
    record_and_drop(*gpu, [&](VkCommandBuffer commands) { tier.record(commands, camera); });
    CHECK(tier.shadow_maps_rendered() == w.lights.size());
    tier.discard_shadows();
    const StandardImages images = tier.render(camera);
    CHECK(tier.shadow_maps_rendered() == 2 * w.lights.size());
    // The same frame as a tier that dropped nothing, to the bit: the same commands on the same
    // device.
    CHECK(images.illuminance_lux == expected.illuminance_lux);
    CHECK(umbra_pixels(images, camera).lit == 0);

    // A dropped frame that drew no maps, or a camera the tier refused, loses nothing: the next
    // frame draws none.
    record_and_drop(*gpu, [&](VkCommandBuffer commands) { tier.record(commands, camera); });
    tier.discard_shadows();
    world::Camera refused = camera;
    refused.forward = dvec3(0.0);
    record_and_drop(*gpu, [&](VkCommandBuffer commands) {
        CHECK_THROWS_AS(tier.record(commands, refused), std::invalid_argument);
    });
    tier.discard_shadows();
    CHECK(tier.render(camera).illuminance_lux == expected.illuminance_lux);
    CHECK(tier.shadow_maps_rendered() == 2 * w.lights.size());
}

TEST_CASE("shadows: frames in flight, the maps drawn again between them, draw what a new tier "
          "draws, without hazards",
          "[gpu][shadows][standard]") {
    // record() waits for the lighting pass's reads of earlier frames before drawing the maps
    // again, and for their drawing of the maps through the barrier that ends it (shadows.cpp):
    // here no frame is waited for before the next is submitted, so synchronisation validation
    // sees every hazard there would be between them.
    const std::unique_ptr<Device> gpu = make_device();
    const world::World w = two_spots_world();
    const Scene scene(*gpu, w, no_loader());
    const world::Camera camera = two_spots_camera();
    const StandardTier fresh(*gpu, scene, w.lights, two_spots_width, two_spots_height);
    const StandardImages expected = fresh.render(camera);

    const StandardTier tier(*gpu, scene, w.lights, two_spots_width, two_spots_height);
    {
        InFlight frames(*gpu);
        frames.submit([&](VkCommandBuffer commands) { tier.record(commands, camera); }); // maps
        tier.discard_shadows(); // as if it had not run: the next frame draws them again
        frames.submit([&](VkCommandBuffer commands) { tier.record(commands, camera); }); // maps
        frames.submit([&](VkCommandBuffer commands) { tier.record(commands, camera); });
        frames.wait();
    }
    CHECK(tier.shadow_maps_rendered() == 2 * w.lights.size());
    CHECK(tier.render(camera).illuminance_lux == expected.illuminance_lux);
}

TEST_CASE("shadows: the atlas's maps drawn again with earlier drawings still in flight",
          "[gpu][shadows]") {
    const std::unique_ptr<Device> gpu = make_device();
    const world::World w = two_spots_world();
    const Scene scene(*gpu, w, no_loader());
    LightTable table = cs::gpu::make_light_table(w.lights);
    ShadowAtlas atlas(*gpu, table.lights);
    atlas.set_scene(scene);
    const ShadowLayout layout = atlas.layout();
    std::size_t rendered = 0;
    {
        InFlight submissions(*gpu);
        submissions.submit([&](VkCommandBuffer commands) { rendered += atlas.record(commands); });
        atlas.set_lights(shadowed_table(two_spots(light1_m + dvec3(0.1, 0.0, 0.0)), layout).lights);
        submissions.submit([&](VkCommandBuffer commands) { rendered += atlas.record(commands); });
        atlas.invalidate();
        submissions.submit([&](VkCommandBuffer commands) { rendered += atlas.record(commands); });
        submissions.wait();
    }
    // Both, light 1 alone, then both again.
    CHECK(rendered == 5);
    CHECK(atlas.maps_rendered() == 5);
}

TEST_CASE("shadows: a resized Standard tier keeps its shadow maps and draws as a new tier of that "
          "size",
          "[gpu][shadows][standard]") {
    const std::unique_ptr<Device> gpu = make_device();
    const world::World w = two_spots_world();
    const Scene scene(*gpu, w, no_loader());
    const world::Camera camera = two_spots_camera();
    StandardTier tier(*gpu, scene, w.lights, 33, 17);
    (void)tier.render(camera);
    CHECK(tier.shadow_maps_rendered() == w.lights.size());

    tier.resize(two_spots_width, two_spots_height);
    CHECK(tier.width() == two_spots_width);
    CHECK(tier.height() == two_spots_height);
    const StandardImages resized = tier.render(camera);
    REQUIRE(resized.radiance.width() == two_spots_width);
    REQUIRE(resized.radiance.height() == two_spots_height);
    CHECK(tier.shadow_maps_rendered() == w.lights.size()); // not rendered again
    CHECK(umbra_pixels(resized, camera).lit == 0);
    const StandardTier fresh(*gpu, scene, w.lights, two_spots_width, two_spots_height);
    CHECK(resized.illuminance_lux == fresh.render(camera).illuminance_lux);

    // The same size changes nothing; a size it refuses leaves it as it was.
    const VkImageView view = tier.hdr_view();
    tier.resize(two_spots_width, two_spots_height);
    CHECK(tier.hdr_view() == view);
    CHECK_THROWS_AS(tier.resize(0, two_spots_height), std::invalid_argument);
    CHECK_THROWS_AS(tier.resize(two_spots_width, std::numeric_limits<std::uint32_t>::max()),
                    std::invalid_argument);
    CHECK(tier.width() == two_spots_width);
    CHECK(tier.height() == two_spots_height);
    CHECK(tier.hdr_view() == view);
    CHECK(tier.render(camera).illuminance_lux == resized.illuminance_lux);
}

TEST_CASE("shadows: a Standard tier without lights renders no map", "[gpu][shadows][standard]") {
    const std::unique_ptr<Device> gpu = make_device();
    const world::World w = two_spots_world({}, {});
    const Scene scene(*gpu, w, no_loader());
    const StandardTier tier(*gpu, scene, w.lights, 17, 17);
    (void)tier.render(looking_down(0.0, 0.0, 0.5, 4.0));
    CHECK(tier.shadow_maps_rendered() == 0);
}

// ---- A shadow, against the analytic answer -----------------------------------------------------

namespace {

// The signed distance from a floor point to a square of half-width half_m centred on the origin
// and turned turn_rad about z: Euclidean outside it, minus the distance to its nearest side
// inside.
double square_distance_m(dvec3 p, double half_m, double turn_rad) {
    const double c = std::cos(turn_rad);
    const double s = std::sin(turn_rad);
    const glm::dvec2 q{std::abs(c * p.x + s * p.y) - half_m, std::abs(-s * p.x + c * p.y) - half_m};
    return glm::length(glm::max(q, glm::dvec2(0.0))) + std::min(std::max(q.x, q.y), 0.0);
}

} // namespace

TEST_CASE(
    "shadows: an opaque square between a spot and the floor, square to the map or turned 20, "
    "30 or 45 degrees, leaves 0 lux in its umbra and I cos / d^2 outside it, the edge filtered "
    "within shadow_footprint_m",
    "[gpu][shadows][accuracy]") {
    // A uniform 60 degree cone 2 m above the floor, aimed straight down, and a 0.4 m square at
    // z = 1 centred under it, its sides along the map's axes or turned about z. From
    // a point light the square's shadow is the square scaled by 2 / 1 from the light: a 0.8 m
    // square on the floor, turned as the square is. The cone lights the floor out to
    // 2 tan 30 = 1.155 m.
    //
    // A floor point at signed Euclidean distance s from the shadow (negative inside):
    // - inside it by more than the footprint (s < -footprint): the light is hidden, 0 lux;
    // - outside by more than the footprint (s > footprint): I cos / d^2, the uniform cone's I
    //   exact in the tier's table;
    // - between: some fraction of it, from 0 to 1 (percentage-closer filtering).
    // The floor is perpendicular to the light's axis, so every floor point is 2 m along it, and
    // the map's texel is the same size everywhere on it; the footprint divides it by the cosine
    // of incidence, which only widens it off the axis. The filter reads texels within 2 texels of
    // the projection along each of the map's axes, so an edge at 45 degrees to them is reached
    // from the square's corners, 2 sqrt(2) texels away: the footprint's reach (shadows.hpp).
    // Whether a corner tap crosses an edge depends on where the edge falls between texels; along
    // a side turned exactly 45 degrees that phase is the same everywhere, so the sides at 20 and
    // 30 degrees, which sweep through every phase, are the ones that catch a short reach. With a
    // reach of 2 texels, 4 pixels of their umbras read light on lavapipe and RADV alike.
    //
    // Tolerances: outside the shadow, 1e-3, the agreement the Standard tier's accuracy tests
    // hold it to against the engine (float arithmetic, a few 1e-6; a filter that does not return
    // exactly 1 in the open shows above it). In the umbra, 1e-6 of the unshadowed value: the
    // filter's weight is exactly 0 there, and any light that leaks past is an error.
    const double turn_deg = GENERATE(0.0, 20.0, 30.0, 45.0);
    INFO("the square turned " << turn_deg << " degrees");
    const double turn = turn_deg * degrees;
    const std::unique_ptr<Device> gpu = make_device();
    const dvec3 light_m{0.0, 0.0, 2.0};
    world::World w;
    w.meshes = {floor_mesh(0.0, 0.0, 10.0, 10.0), floor_mesh(0.0, 0.0, 0.2, 0.2, 1.0)};
    w.materials = {world::LambertMaterial{dvec3(0.8)}};
    world::Instance square = instance(1, 0);
    square.transform[0] = glm::dvec4(std::cos(turn), std::sin(turn), 0.0, 0.0);
    square.transform[1] = glm::dvec4(-std::sin(turn), std::cos(turn), 0.0, 0.0);
    w.instances = {instance(0, 0), square};
    w.lights = {spot_light(light_m, {0.0, 0.0, 0.0}, uniform_cone(60.0 * degrees))};
    const world::Light& lamp = w.lights.front();
    const Scene scene(*gpu, w, no_loader());

    const ShadowLayout layout = cs::gpu::shadow_layout(1, max_image_dimension(*gpu));
    const LightData data = shadowed_table(w.lights, layout).lights.front();
    const dvec3 up{0.0, 0.0, 1.0};
    constexpr double shadow_half_m = 0.4;
    // The footprint on the axis: 2 sqrt(2) + 0.5 = 3.33 texels of 2.3 mm, so 8 mm; the regions
    // below are centimetres wide.
    const double footprint_on_axis = cs::gpu::shadow_footprint_m(data, layout, {}, up);
    REQUIRE(footprint_on_axis > 0.0);
    REQUIRE(footprint_on_axis < 0.02);

    SECTION("the whole lit floor, seen from between the square and the floor") {
        // 2.4 m square in 121 x 121 pixels of 2 cm, from 0.5 m up: below the square, so the
        // camera sees only the floor.
        constexpr int size = 121;
        const StandardTier tier(*gpu, scene, w.lights, size, size);
        const world::Camera camera = looking_down(0.0, 0.0, 0.5, 2.4);
        const StandardImages images = tier.render(camera);

        int umbra = 0;
        int open = 0;
        int edge = 0;
        double worst_open = 0.0;
        double worst_umbra = 0.0;
        for (int y = 0; y < size; ++y) {
            for (int x = 0; x < size; ++x) {
                const dvec3 p = floor_point(camera, size, size, x, y);
                // Inside the cone by half a degree, away from its hard edge.
                if (std::atan(std::hypot(p.x, p.y) / light_m.z) > 29.5 * degrees) {
                    continue;
                }
                const double expected = unshadowed_floor_lux(lamp, p);
                REQUIRE(expected > 0.0);
                const double footprint = cs::gpu::shadow_footprint_m(data, layout, p, up);
                const double s = square_distance_m(p, shadow_half_m, turn);
                const double lux = lux_at(images, x, y);
                if (s < -footprint) {
                    ++umbra;
                    worst_umbra = std::max(worst_umbra, lux / expected);
                } else if (s > footprint) {
                    ++open;
                    worst_open = std::max(worst_open, std::abs(lux / expected - 1.0));
                } else {
                    ++edge;
                    if (!(lux >= 0.0 && lux <= expected * (1.0 + 1e-3))) {
                        FAIL_CHECK("pixel (" << x << ", " << y << ") at the edge reads " << lux
                                             << " lux, outside [0, " << expected << "]");
                    }
                }
            }
        }
        INFO(umbra << " pixels in the umbra, " << open << " in the open, " << edge
                   << " at the edge; worst umbra " << worst_umbra << " of the unshadowed value, "
                   << "worst open " << worst_open);
        // The umbra is 0.8 m square, (0.8 / 0.02)^2 = 1600 pixels, less its edge; the open floor
        // within 29.5 degrees, pi 1.13^2 - 0.64 = 3.4 m^2, 8500 pixels.
        CHECK(umbra > 1200);
        CHECK(open > 6000);
        CHECK(worst_umbra <= 1e-6);
        CHECK(worst_open <= 1e-3);
    }

    SECTION("across the middle of one of the shadow's sides, at 0.3 mm a pixel") {
        // Centred on the middle of the side facing +x (turned with the square), 129 x 65 pixels
        // over 79 x 40 mm: the edge's blur, a few millimetres either side, spans a dozen pixels
        // and more. Turned 45 degrees, the side crosses the picture diagonally.
        constexpr int width = 129;
        constexpr int height = 65;
        const StandardTier tier(*gpu, scene, w.lights, width, height);
        const world::Camera camera =
            looking_down(shadow_half_m * std::cos(turn), shadow_half_m * std::sin(turn), 0.5, 0.04);
        const StandardImages images = tier.render(camera);

        int umbra = 0;
        int open = 0;
        int between = 0; // strictly between dark and lit: the filter at work
        for (int y = 0; y < height; ++y) {
            for (int x = 0; x < width; ++x) {
                const dvec3 p = floor_point(camera, width, height, x, y);
                const double expected = unshadowed_floor_lux(lamp, p);
                const double footprint = cs::gpu::shadow_footprint_m(data, layout, p, up);
                const double s = square_distance_m(p, shadow_half_m, turn);
                const double lux = lux_at(images, x, y);
                INFO("pixel (" << x << ", " << y << ") at (" << p.x << ", " << p.y << ") m, " << s
                               << " m from the shadow: " << lux << " lux, unshadowed " << expected
                               << ", footprint " << footprint);
                if (s < -footprint) {
                    ++umbra;
                    if (!(lux <= 1e-6 * expected)) {
                        FAIL_CHECK("lit in the umbra");
                    }
                } else if (s > footprint) {
                    ++open;
                    if (!(std::abs(lux / expected - 1.0) <= 1e-3)) {
                        FAIL_CHECK("not fully lit in the open");
                    }
                } else {
                    if (!(lux >= 0.0 && lux <= expected * (1.0 + 1e-3))) {
                        FAIL_CHECK("outside [0, unshadowed] at the edge");
                    }
                    const double v = lux / expected;
                    if (v > 0.02 && v < 0.98) {
                        ++between;
                    }
                }
            }
        }
        INFO(umbra << " pixels in the umbra, " << open << " in the open, " << between
                   << " partly lit");
        CHECK(umbra > 1000);
        CHECK(open > 1000);
        // A filtered edge: an unfiltered map would give only 0 and full. The blur is about 2
        // texels (4.5 mm) either side, some 14 pixels of each of the 65 rows; 5 rows' worth is
        // asked for.
        CHECK(between >= 5 * height);
    }
}

TEST_CASE("shadows: a plane lit at a steep incidence does not shadow itself",
          "[gpu][shadows][accuracy]") {
    // The floor alone, under a uniform 20 degree cone 2 m away aimed at the origin from 70 (then
    // 80) degrees off the floor's normal: across the lit patch the light meets the floor at 60 to
    // 80 (70 to 90) degrees. Nothing else is in the scene, so the only surface in the map is the
    // floor itself, and every lit pixel must read I cos / d^2: any texel of the floor that
    // shadows the floor near it (acne) reads less. 1e-3 as above.
    const std::unique_ptr<Device> gpu = make_device();
    for (const double incidence_deg : {70.0, 80.0}) {
        INFO("aimed " << incidence_deg << " degrees from the floor's normal");
        const double a = incidence_deg * degrees;
        const dvec3 light_m = 2.0 * dvec3(-std::sin(a), 0.0, std::cos(a));
        world::World w;
        w.meshes = {floor_mesh(0.0, 0.0, 10.0, 10.0)};
        w.materials = {world::LambertMaterial{dvec3(0.8)}};
        w.instances = {instance(0, 0)};
        w.lights = {spot_light(light_m, {0.0, 0.0, 0.0}, uniform_cone(20.0 * degrees))};
        const world::Light& lamp = w.lights.front();
        const Scene scene(*gpu, w, no_loader());

        // x from -1.1 to 2.1 m, y from -0.8 to 0.8 m, in 2 cm pixels, from 0.2 m up (below the
        // lights, which are not geometry anyway).
        constexpr int width = 161;
        constexpr int height = 81;
        const StandardTier tier(*gpu, scene, w.lights, width, height);
        const world::Camera camera = looking_down(0.5, 0.0, 0.2, 1.6);
        const StandardImages images = tier.render(camera);

        int checked = 0;
        int dark = 0;
        double worst = 0.0;
        for (int y = 0; y < height; ++y) {
            for (int x = 0; x < width; ++x) {
                const dvec3 p = floor_point(camera, width, height, x, y);
                const dvec3 from_light = glm::normalize(p - light_m);
                // Inside the cone by a degree, away from its hard edge.
                if (std::acos(std::clamp(glm::dot(from_light, lamp.luminaire.axis()), -1.0, 1.0)) >
                    9.0 * degrees) {
                    continue;
                }
                const double expected = unshadowed_floor_lux(lamp, p);
                REQUIRE(expected > 0.0);
                const double lux = lux_at(images, x, y);
                ++checked;
                const double error = std::abs(lux / expected - 1.0);
                worst = std::max(worst, error);
                if (error > 1e-3) {
                    ++dark;
                }
            }
        }
        INFO(checked << " lit pixels checked, " << dark << " off by more than 1e-3, worst "
                     << worst);
        CHECK(checked > 1000);
        CHECK(dark == 0);
    }
}
