// SPDX-License-Identifier: Apache-2.0

// Several textures in one scene (issue #214, M2-56): gpu::Scene keeps its textures, their staged
// pixels and the materials' indices in step when an asset fails to load, asks the device about
// RGBA16F once, and the Standard tier draws every work with its own texture while its draws switch
// between textures, a Lambert and a painting whose image failed.
//
// The gallery of these tests is five 1 m squares in a row on the floor, drawn left to right:
//
//   draw     0           1           2           3                   4
//   shows    A, 8 x 8    a Lambert   B, 4 x 2    A, from another     F, which fails to load:
//                                                material            its base colour
//
// The materials are in another order, so that B is texture 0 and A texture 1:
//
//   materials   0 Lambert, 1 painting of B, 2 painting of F, 3 painting of A, 4 painting of A
//
// F is the second of the three assets the materials name, and its loader throws std::bad_alloc.
// Every painting with an image has a base colour of its own that is not what it shows, so a
// material given no texture, or another's, shows.
//
// Every test that needs a device starts with make_device() (gpu_test.hpp): without a Vulkan
// device it skips, and with CS_REQUIRE_GPU=1 it fails. The harness (main.cpp) fails the running
// test on any validation warning or error, so every test here is also validation-clean. Scenes and
// tiers are declared after the device, so they are destroyed before it.

#include "gpu_test.hpp"

#include <cs/assets/texture.hpp>
#include <cs/core/colour.hpp>
#include <cs/core/image.hpp>
#include <cs/geom/mesh.hpp>
#include <cs/gpu/device.hpp>
#include <cs/gpu/scene.hpp>
#include <cs/gpu/standard_tier.hpp>
#include <cs/light/distribution.hpp>
#include <cs/light/luminaire.hpp>
#include <cs/world/ids.hpp>
#include <cs/world/world.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <glm/geometric.hpp>
#include <glm/vec3.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <map>
#include <memory>
#include <new>
#include <numbers>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

using Catch::Matchers::ContainsSubstring;
using cs::gpu::Device;
using cs::gpu::MaterialData;
using cs::gpu::no_texture;
using cs::gpu::Scene;
using cs::gpu::SceneBufferKind;
using cs::gpu::StandardImages;
using cs::gpu::StandardTier;
using cs::gpu::TextureLoader;
using cs::gpu::test::make_device;
using cs::world::AssetRef;
using glm::dvec3;

namespace world = cs::world;

namespace {

constexpr double pi = std::numbers::pi;

// Textures are uploaded as half floats (scene.hpp), which have 11 significant bits: a value in
// [0, 1] comes back within 2.4e-4 of itself when rounded to nearest, within 4.9e-4 if truncated.
// 1e-3 is twice the worst case, as in test_scene.cpp; a texel of the other texture, white, or a
// base colour is off by more than 0.1.
constexpr double texel_tolerance = 1e-3;
// Base colours and the light are floats: a few dozen float operations, as in
// test_standard_tier.cpp.
constexpr double float_tolerance = 1e-4;

// ---- The gallery's assets and colours ----------------------------------------------------------

AssetRef asset(char digit) {
    return AssetRef{std::string(64, digit), "png"};
}

const AssetRef asset_a = asset('a');
const AssetRef asset_b = asset('b');
const AssetRef asset_f = asset('f');

constexpr dvec3 lambert_albedo{0.4, 0.6, 0.3};
constexpr dvec3 base_of_b{0.9, 0.1, 0.1};    // not shown: B's texture is
constexpr dvec3 base_of_f{0.15, 0.35, 0.55}; // shown: F fails to load
constexpr dvec3 base_of_a{0.1, 0.9, 0.1};    // not shown
constexpr dvec3 base_of_a2{0.1, 0.1, 0.9};   // not shown

// A linear image whose every value is different and in (0, 1), starting above `start`, so that a
// texel read from the wrong place, the wrong level or the other texture shows: value k of the
// image (row-major, three per pixel) is start + (k + 1) / (3 w h + 1) * 0.4.
cs::Image graded_image(int width, int height, float start) {
    cs::Image image(width, height);
    const float n = static_cast<float>(3 * width * height + 1);
    for (int y = 0; y < height; ++y) {
        for (int x = 0; x < width; ++x) {
            const int k = 3 * (y * width + x);
            image.at(x, y) = cs::Rgb{start + 0.4f * static_cast<float>(k + 1) / n,
                                     start + 0.4f * static_cast<float>(k + 2) / n,
                                     start + 0.4f * static_cast<float>(k + 3) / n};
        }
    }
    return image;
}

// One colour everywhere, at every level, so that no filtering can change it.
cs::assets::Texture uniform_texture(int width, int height, dvec3 colour) {
    cs::Image image(width, height);
    for (int y = 0; y < height; ++y) {
        for (int x = 0; x < width; ++x) {
            image.at(x, y) = cs::Rgb{static_cast<float>(colour.r), static_cast<float>(colour.g),
                                     static_cast<float>(colour.b)};
        }
    }
    return cs::assets::Texture{cs::assets::build_mip_chain(image)};
}

// Gives A and B from the map, and throws std::bad_alloc for F, as an allocation that fails while
// F is decoded would. Counts its calls by asset. Both maps must outlive it.
TextureLoader gallery_loader(const std::map<std::string, cs::assets::Texture>& textures,
                             std::map<std::string, int>& calls) {
    return [&textures, &calls](const AssetRef& ref) -> cs::assets::Texture {
        ++calls[ref.sha256];
        if (ref == asset_f) {
            throw std::bad_alloc();
        }
        return textures.at(ref.sha256);
    };
}

// ---- The gallery's world -----------------------------------------------------------------------

// A 1 m square in the plane z = 0, centred on (cx, 0), facing +z, uv from 0 to 1: two triangles.
cs::geom::Mesh square_mesh(double cx) {
    cs::geom::Mesh mesh;
    mesh.positions = {
        {cx - 0.5, -0.5, 0.0}, {cx + 0.5, -0.5, 0.0}, {cx + 0.5, 0.5, 0.0}, {cx - 0.5, 0.5, 0.0}};
    mesh.normals.assign(4, dvec3(0.0, 0.0, 1.0));
    mesh.uvs = {{0.0, 1.0}, {1.0, 1.0}, {1.0, 0.0}, {0.0, 0.0}};
    mesh.indices = {0, 1, 2, 0, 2, 3};
    return mesh;
}

world::PaintingSurface painting(const AssetRef& image, dvec3 base_colour) {
    world::PaintingSurface surface;
    surface.parameters.base.color = base_colour;
    surface.image = image;
    return surface;
}

world::Instance instance(std::uint32_t mesh, std::uint32_t material) {
    world::Instance result;
    result.mesh = mesh;
    result.material = material;
    return result;
}

// An isotropic light: a uniform cone over the whole sphere, I candela everywhere (as in
// test_standard_tier.cpp).
world::Light isotropic_light(dvec3 position_m, double intensity_cd) {
    const auto spot =
        std::make_shared<const cs::light::GenericSpot>(4.0 * pi * intensity_cd, 2.0 * pi, 2.0 * pi);
    return world::Light{
        .entity = world::Id{},
        .luminaire = cs::light::Luminaire(position_m, position_m + dvec3(0.0, 0.0, -1.0), spot),
        .spot = spot,
        .colour_temperature_k = 3000.0};
}

constexpr dvec3 light_position_m{0.0, 0.0, 3.0};
constexpr double light_intensity_cd = 1000.0;

// The squares' centres along x, in draw order.
constexpr std::array<double, 5> square_x_m{-3.0, -1.5, 0.0, 1.5, 3.0};

// The gallery of the header: five squares drawn in the order A, Lambert, B, A, F.
world::World gallery_world() {
    world::World w;
    for (const double x : square_x_m) {
        w.meshes.push_back(square_mesh(x));
    }
    w.materials = {world::LambertMaterial{lambert_albedo}, painting(asset_b, base_of_b),
                   painting(asset_f, base_of_f), painting(asset_a, base_of_a),
                   painting(asset_a, base_of_a2)};
    w.instances = {instance(0, 3), instance(1, 0), instance(2, 1), instance(3, 4), instance(4, 2)};
    w.lights = {isotropic_light(light_position_m, light_intensity_cd)};
    return w;
}

// ---- The device's answer about RGBA16F, faked ---------------------------------------------------

// volk loads every Vulkan function into a process-wide pointer (device.hpp), so a test can stand
// in for one. While a FormatQueryFake lives, vkGetPhysicalDeviceImageFormatProperties counts its
// calls and answers fake_result, or passes the question on to the device when that is VK_SUCCESS.
PFN_vkGetPhysicalDeviceImageFormatProperties real_format_query = nullptr;
VkResult fake_result = VK_SUCCESS;
int format_queries = 0;

VKAPI_ATTR VkResult VKAPI_CALL fake_format_query(VkPhysicalDevice physical_device, VkFormat format,
                                                 VkImageType type, VkImageTiling tiling,
                                                 VkImageUsageFlags usage, VkImageCreateFlags flags,
                                                 VkImageFormatProperties* properties) {
    ++format_queries;
    if (fake_result == VK_SUCCESS) {
        return real_format_query(physical_device, format, type, tiling, usage, flags, properties);
    }
    return fake_result;
}

class FormatQueryFake {
  public:
    explicit FormatQueryFake(VkResult result) {
        real_format_query = vkGetPhysicalDeviceImageFormatProperties;
        fake_result = result;
        format_queries = 0;
        vkGetPhysicalDeviceImageFormatProperties = fake_format_query;
    }
    ~FormatQueryFake() { vkGetPhysicalDeviceImageFormatProperties = real_format_query; }
    FormatQueryFake(const FormatQueryFake&) = delete;
    FormatQueryFake& operator=(const FormatQueryFake&) = delete;

    int calls() const { return format_queries; }
};

// ---- Comparing
// -----------------------------------------------------------------------------------

bool near(double actual, double expected, double tolerance) {
    return std::abs(actual - expected) <= tolerance * std::abs(expected);
}

// The largest difference of any channel of any pixel; the sizes must match.
float max_abs_difference(const cs::Image& a, const cs::Image& b) {
    REQUIRE(a.width() == b.width());
    REQUIRE(a.height() == b.height());
    float worst = 0.0f;
    for (int y = 0; y < a.height(); ++y) {
        for (int x = 0; x < a.width(); ++x) {
            const cs::Rgb& p = a.at(x, y);
            const cs::Rgb& q = b.at(x, y);
            worst =
                std::max({worst, std::abs(p.r - q.r), std::abs(p.g - q.g), std::abs(p.b - q.b)});
        }
    }
    return worst;
}

} // namespace

// ---- Keeping textures in step ------------------------------------------------------------------

TEST_CASE("scene textures: a loader that throws std::bad_alloc for the second of three assets "
          "costs that painting alone; every other material keeps its own texture and pixels",
          "[gpu][scene]") {
    const std::unique_ptr<Device> gpu = make_device();
    // Graded, of different sizes and ranges, so that every texel of every level is its own.
    const std::map<std::string, cs::assets::Texture> textures{
        {asset_a.sha256,
         cs::assets::Texture{cs::assets::build_mip_chain(graded_image(8, 8, 0.1f))}},
        {asset_b.sha256,
         cs::assets::Texture{cs::assets::build_mip_chain(graded_image(4, 2, 0.55f))}}};
    std::map<std::string, int> calls;
    const Scene scene(*gpu, gallery_world(), gallery_loader(textures, calls));

    // Each asset is asked for once, however many materials show it.
    CHECK(calls[asset_a.sha256] == 1);
    CHECK(calls[asset_b.sha256] == 1);
    CHECK(calls[asset_f.sha256] == 1);

    // Exactly one problem, F's.
    REQUIRE(scene.problems().size() == 1);
    CHECK(scene.problems()[0].asset == asset_f);
    CHECK_FALSE(scene.problems()[0].reason.empty());

    // B first, as the materials name it first; then A.
    REQUIRE(scene.textures().size() == 2);
    CHECK(scene.textures()[0].asset == asset_b);
    CHECK(scene.textures()[0].width == 4);
    CHECK(scene.textures()[0].height == 2);
    CHECK(scene.textures()[0].mip_levels == 3);
    CHECK(scene.textures()[1].asset == asset_a);
    CHECK(scene.textures()[1].width == 8);
    CHECK(scene.textures()[1].height == 8);
    CHECK(scene.textures()[1].mip_levels == 4);

    // Every material with its own texture, F's with none: on the host and on the GPU alike.
    const std::array<std::uint32_t, 5> expected{no_texture, 0, no_texture, 1, 1};
    const std::span<const MaterialData> materials = scene.material_data();
    REQUIRE(materials.size() == expected.size());
    const std::vector<std::byte> bytes = scene.download(SceneBufferKind::materials);
    REQUIRE(bytes.size() == expected.size() * sizeof(MaterialData));
    for (std::size_t m = 0; m < expected.size(); ++m) {
        INFO("material " << m);
        CHECK(materials[m].texture == expected[m]);
        MaterialData downloaded;
        std::memcpy(&downloaded, bytes.data() + m * sizeof(MaterialData), sizeof downloaded);
        CHECK(downloaded.texture == expected[m]);
    }

    // Every level of both textures holds its own asset's pixels: the staged pixels were in step
    // with the textures (were they shorter, the upload would read past their end, which the
    // debug build's AddressSanitizer reports).
    for (std::uint32_t t = 0; t < scene.textures().size(); ++t) {
        const cs::assets::Texture& source = textures.at(scene.textures()[t].asset.sha256);
        REQUIRE(scene.textures()[t].mip_levels == source.levels.size());
        for (std::uint32_t level = 0; level < scene.textures()[t].mip_levels; ++level) {
            INFO("texture " << t << ", level " << level);
            CHECK(max_abs_difference(scene.download_texture(t, level), source.levels[level]) <=
                  texel_tolerance);
        }
    }
}

// ---- Asking the device once --------------------------------------------------------------------

TEST_CASE("scene textures: the device is asked about RGBA16F once, before any image is loaded; "
          "VK_ERROR_FORMAT_NOT_SUPPORTED makes every texture a problem, any other error throws",
          "[gpu][scene]") {
    const std::unique_ptr<Device> gpu = make_device();
    // Three assets that all load.
    const std::map<std::string, cs::assets::Texture> textures{
        {asset_a.sha256, uniform_texture(8, 8, {0.2, 0.5, 0.7})},
        {asset_b.sha256, uniform_texture(4, 2, {0.65, 0.3, 0.1})},
        {asset_f.sha256, uniform_texture(2, 2, {0.3, 0.3, 0.3})}};
    int loads = 0;
    const TextureLoader loader = [&textures, &loads](const AssetRef& ref) {
        ++loads;
        return textures.at(ref.sha256);
    };
    const world::World w = gallery_world();

    SECTION("a device that answers is asked once for three textures") {
        const FormatQueryFake fake(VK_SUCCESS);
        const Scene scene(*gpu, w, loader);
        CHECK(fake.calls() == 1);
        CHECK(scene.problems().empty());
        CHECK(scene.textures().size() == 3);
    }

    SECTION("VK_ERROR_FORMAT_NOT_SUPPORTED: every texture is a problem, and the scene builds") {
        const FormatQueryFake fake(VK_ERROR_FORMAT_NOT_SUPPORTED);
        const Scene scene(*gpu, w, loader);
        CHECK(fake.calls() == 1);
        CHECK(scene.textures().empty());
        REQUIRE(scene.problems().size() == 3);
        for (const cs::gpu::TextureProblem& problem : scene.problems()) {
            INFO(problem.asset.sha256);
            CHECK_THAT(problem.reason, ContainsSubstring("cannot sample RGBA16F"));
        }
        for (const MaterialData& material : scene.material_data()) {
            CHECK(material.texture == no_texture);
        }
        CHECK(scene.download(SceneBufferKind::vertices).size() == 5 * 4 * sizeof(cs::gpu::Vertex));
    }

    SECTION("any other error throws std::runtime_error before any image is loaded") {
        for (const VkResult error : {VK_ERROR_OUT_OF_HOST_MEMORY, VK_ERROR_OUT_OF_DEVICE_MEMORY}) {
            INFO("VkResult " << static_cast<int>(error));
            loads = 0;
            const FormatQueryFake fake(error);
            CHECK_THROWS_AS(Scene(*gpu, w, loader), std::runtime_error);
            CHECK(fake.calls() == 1);
            CHECK(loads == 0);
        }
    }
}

// ---- One frame, several textures ---------------------------------------------------------------

TEST_CASE("scene textures: one Standard frame of the gallery shows every work with its own "
          "texture, through draws A, Lambert, B, A, and a failed asset as its base colour",
          "[gpu][scene][standard]") {
    const std::unique_ptr<Device> gpu = make_device();
    constexpr dvec3 colour_of_a{0.2, 0.5, 0.7};
    constexpr dvec3 colour_of_b{0.65, 0.3, 0.1};
    const std::map<std::string, cs::assets::Texture> textures{
        {asset_a.sha256, uniform_texture(8, 8, colour_of_a)},
        {asset_b.sha256, uniform_texture(4, 2, colour_of_b)}};
    std::map<std::string, int> calls;
    const world::World w = gallery_world();
    const Scene scene(*gpu, w, gallery_loader(textures, calls));
    REQUIRE(scene.problems().size() == 1);
    CHECK(scene.problems()[0].asset == asset_f);
    REQUIRE(scene.textures().size() == 2);

    // Looking straight down, orthographic, 5 cm a pixel: 7.5 x 1.5 m. Every edge of every square
    // lies on a boundary between pixels, so each pixel's centre is 2.5 cm inside a square or
    // outside all of them, and no pixel is shared.
    constexpr int width = 150;
    constexpr int height = 30;
    constexpr double pixel_m = 0.05;
    world::Camera camera;
    camera.projection = world::Projection::orthographic;
    camera.position_m = {0.0, 0.0, 1.0};
    camera.forward = {0.0, 0.0, -1.0};
    camera.up = {0.0, 1.0, 0.0};
    camera.vertical_extent_m = height * pixel_m;
    const StandardTier tier(*gpu, scene, w.lights, width, height);
    const StandardImages images = tier.render(camera);
    REQUIRE(images.radiance.width() == width);
    REQUIRE(images.radiance.height() == height);

    // What each square shows, in draw order, and how closely.
    struct Shown {
        const char* what;
        dvec3 albedo;
        double tolerance;
    };
    const std::array<Shown, 5> shown{
        Shown{"A", colour_of_a, texel_tolerance},
        Shown{"the Lambert", lambert_albedo, float_tolerance},
        Shown{"B", colour_of_b, texel_tolerance},
        Shown{"A, from another material", colour_of_a, texel_tolerance},
        Shown{"F's base colour", base_of_f, float_tolerance}};

    const dvec3 rgb = cs::cct_to_linear_rgb(3000.0);
    const dvec3 light_colour = rgb / cs::luminance(rgb);
    std::array<int, 5> pixels_of{};
    int wrong = 0;
    for (int y = 0; y < height; ++y) {
        for (int x = 0; x < width; ++x) {
            // The point of the floor the pixel's centre sees (standard_tier.hpp's convention).
            const dvec3 point{(x + 0.5 - 0.5 * width) * pixel_m, (0.5 * height - y - 0.5) * pixel_m,
                              0.0};
            const cs::Rgb& radiance = images.radiance.at(x, y);
            const float lux = images.illuminance_lux[static_cast<std::size_t>(y) * width + x];

            std::optional<std::size_t> square;
            for (std::size_t s = 0; s < square_x_m.size(); ++s) {
                if (std::abs(point.x - square_x_m[s]) < 0.5 && std::abs(point.y) < 0.5) {
                    square = s;
                }
            }
            bool right = false;
            if (!square) {
                right =
                    radiance.r == 0.0f && radiance.g == 0.0f && radiance.b == 0.0f && lux == 0.0f;
            } else {
                ++pixels_of[*square];
                const dvec3 to_light = light_position_m - point;
                const double d = glm::length(to_light);
                const double expected_lux = light_intensity_cd * (to_light.z / d) / (d * d);
                const Shown& s = shown[*square];
                const dvec3 expected = s.albedo / pi * expected_lux * light_colour;
                right = near(lux, expected_lux, float_tolerance) &&
                        near(radiance.r, expected.r, s.tolerance) &&
                        near(radiance.g, expected.g, s.tolerance) &&
                        near(radiance.b, expected.b, s.tolerance);
            }
            if (!right) {
                if (wrong == 0) {
                    UNSCOPED_INFO("first wrong pixel ("
                                  << x << ", " << y << "), which sees "
                                  << (square ? shown[*square].what : "nothing") << ": radiance "
                                  << radiance.r << ", " << radiance.g << ", " << radiance.b
                                  << " nits, " << lux << " lux");
                }
                ++wrong;
            }
        }
    }
    CHECK(wrong == 0);
    // 20 x 20 pixels of each square.
    for (std::size_t s = 0; s < shown.size(); ++s) {
        INFO(shown[s].what);
        CHECK(pixels_of[s] == 400);
    }
}
