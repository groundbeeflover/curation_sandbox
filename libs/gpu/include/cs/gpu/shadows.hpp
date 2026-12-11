// SPDX-License-Identifier: Apache-2.0
#pragma once

// Spotlight shadow maps, cached while nothing moves
// --------------------------------------------------
// The Standard tier's shadows (ADR 0002): one shadow map per light, a square tile of one depth
// atlas, rendered from the light's position along its beam and read with percentage-closer
// filtering. A light's map is rendered again only when the light changes, or when the geometry
// in its frustum does; otherwise frames reuse it.
//
// The map. A light's map is a perspective view from its position, looking along its axis z, with
// its axes x and y across the tile, as light::Luminaire orients them. A point (x, y, z) in the
// light's fixture coordinates (metres, from the light) projects to the atlas at
//
//     uv = shadow_centre + shadow_scale * (x / z, y / z)
//
// (LightData's fields), and its depth is shadow_near_m / z: reversed, 1 at the near plane, 0 at
// infinity, stored as 32-bit floats. The frustum's half-angle is the light's largest lit angle
// (LightData::lit_end), at most max_shadow_half_angle_rad, widened so that every filtered lookup of
// a lit point stays inside the light's tile; shadow_extent is the largest |x / z| and |y / z| the
// map answers for. The map holds every surface of the scene in the frustum, both sides of every
// triangle, from shadow_near_m in front of the light to infinity.
//
// The lookup. A surface point is lit by a light when no surface of its map lies nearer the light
// along the same line. The shader compares the 4 x 4 texels nearest the point's projection, with
// tent weights (as 3 x 3 bilinear taps one texel apart would weigh them), and returns the
// weighted fraction that see the light: the filter blurs a shadow's edge over as far as its
// texels reach, shadow_filter_reach_texels texels of the map from the point's projection. Each
// texel is compared with the
// depth the point's own plane has along that texel's line (receiver-plane depth), so a flat
// surface does not shadow itself however steeply the light meets it; the point is first moved
// shadow_normal_offset_texels texels (the map's texel size at the point's distance) along its
// normal, for the rounding of the comparison itself. A point outside the map's extent, behind the
// light or nearer than shadow_near_m is unshadowed.
//
// What differs from the engine (engine::light_visible), and why. The engine's shadow rays are
// exact for a point light, so its shadow edges are sharp; the map's are blurred over
// shadow_footprint_m of the receiver, the rule the Standard tier's accuracy tests exclude
// (ADR 0002). A surface within shadow_near_m of a light does not shadow it here (the engine's
// gap is shadow_gap_m, about 0.4 mm); a luminaire sits in the surface it hangs from or in front
// of it, and nothing else comes that close. A light whose lit cone is wider than
// max_shadow_half_angle_rad casts no shadow beyond it, where the engine's does.
//
// Glazing (world::Part::glazing, milestone 2's M2-08) is to cast no shadow until milestone 3, as
// in the engine. The scene does not mark glazing yet, so every instance casts a shadow.

#include <cs/gpu/device.hpp>
#include <cs/gpu/scene.hpp>
#include <cs/gpu/standard_tier.hpp>

#include <glm/mat4x4.hpp>
#include <glm/vec3.hpp>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <numbers>
#include <span>
#include <vector>

namespace cs::gpu {

// ---- The atlas's layout ------------------------------------------------------------------------

// A light's tile, in texels on each side, when the atlas has room for it.
inline constexpr std::uint32_t max_shadow_tile_texels = 1024;
// The atlas is at most this many texels on each side (or the device's maxImageDimension2D, if
// smaller): 256 MB of 32-bit depth. With more lights than fit at max_shadow_tile_texels, the tiles
// shrink, to no less than min_shadow_tile_texels.
inline constexpr std::uint32_t max_shadow_atlas_texels = 8192;
inline constexpr std::uint32_t min_shadow_tile_texels = 64;

// The widest a light's map looks, from its axis: 75 degrees.
inline constexpr double max_shadow_half_angle_rad = 75.0 * std::numbers::pi / 180.0;

// Surfaces nearer the light than this, along its axis, cast no shadow.
inline constexpr double shadow_near_m = 0.01;

// The filter (above): how far from the point's projection the centres of the texels it reads
// reach, and how far the point is moved along its normal before the comparison, both in texels
// of the map at the point's distance. Their sum is the footprint, in texels, within which a
// shadow's edge is not where the engine has it. The 4 x 4 texels read lie within 2 texels of the
// projection along each of the map's axes, a square: an edge at an angle to the axes is reached
// from as far as its corners, 2 sqrt(2) texels (Euclidean). A footprint of 2 + 0.5 texels let an
// edge 45 degrees to the axes leak up to 0.6% of the light past it (M2-26's physics review).
inline constexpr double shadow_filter_reach_texels = 2.0 * std::numbers::sqrt2;
inline constexpr double shadow_normal_offset_texels = 0.5;
inline constexpr double shadow_footprint_texels =
    shadow_filter_reach_texels + shadow_normal_offset_texels;

// How the atlas is divided: columns x columns tiles of tile_texels, the lights' maps in their
// order, row by row from the top left.
struct ShadowLayout {
    std::uint32_t columns = 0;
    std::uint32_t tile_texels = 0;
    std::uint32_t atlas_texels = 0; // columns * tile_texels; 0 with no lights
    bool operator==(const ShadowLayout&) const = default;
};

// The layout for light_count lights on a device whose largest 2D image side is
// max_image_dimension (VkPhysicalDeviceLimits::maxImageDimension2D, at least 4096 by Vulkan's
// rules): columns = ceil(sqrt(light_count)), and tiles of max_shadow_tile_texels, or smaller so
// that the atlas fits in max_shadow_atlas_texels and max_image_dimension. Throws
// std::invalid_argument when a tile would be smaller than min_shadow_tile_texels.
ShadowLayout shadow_layout(std::size_t light_count, std::uint32_t max_image_dimension);

// Sets the shadow fields of every light (LightData::shadow_scale, shadow_centre and
// shadow_extent) for its tile in the layout, light k in tile k, from its position, axes and
// lit_end. Throws std::invalid_argument when the layout has fewer tiles than there are lights.
void assign_shadow_maps(std::span<LightData> lights, const ShadowLayout& layout);

// The size of one texel of a light's map at a point distance_m along its axis, across the beam,
// in metres.
double shadow_texel_m(const LightData& light, const ShadowLayout& layout, double distance_m);

// The radius, on a surface, within which the filter moves a shadow's edge from where the engine
// has it: shadow_footprint_texels texels of the light's map at the point, over the cosine of the
// angle between the surface's unit normal and the direction to the light. Infinite when the light
// is behind the surface or along it. The point's light must have its shadow fields assigned.
double shadow_footprint_m(const LightData& light, const ShadowLayout& layout, glm::dvec3 point_m,
                          glm::dvec3 normal);

// ---- The atlas ---------------------------------------------------------------------------------

// The atlas: its depth image, the pass that renders a light's map, and which maps are out of
// date. It keeps a copy of the lights and refers to the scene last given to set_scene, which must
// outlive it or the next set_scene. Destroy it before its Device, and only once every submission
// of what record() recorded has finished.
class ShadowAtlas {
  public:
    // The depth format of the atlas.
    static constexpr VkFormat depth_format = VK_FORMAT_D32_SFLOAT;

    // For the lights of a LightTable: lays the atlas out for them on this device
    // (shadow_layout, with its maxImageDimension2D) and sets their shadow fields for it
    // (assign_shadow_maps), so that the caller uploads them as they are afterwards. Every map
    // starts out of date. Throws as shadow_layout does, std::runtime_error when the device cannot
    // render to and sample D32_SFLOAT (Vulkan requires sampling it, and rendering to it or to
    // X8_D24; the drivers of ADR 0002's minimum specification do both), or on a Vulkan failure.
    ShadowAtlas(const Device& device, std::span<LightData> lights);
    ~ShadowAtlas();

    ShadowAtlas(const ShadowAtlas&) = delete;
    ShadowAtlas& operator=(const ShadowAtlas&) = delete;
    ShadowAtlas(ShadowAtlas&&) = delete;
    ShadowAtlas& operator=(ShadowAtlas&&) = delete;

    [[nodiscard]] const ShadowLayout& layout() const { return layout_; }
    [[nodiscard]] std::size_t light_count() const { return lights_.size(); }

    // The lights again, as many as before: a light whose position or axes differ from the last
    // ones given has its map marked out of date. Its intensity and colour do not change its
    // shadows. Each light's shadow fields must be those assign_shadow_maps gives it for its tile
    // of this atlas's layout, which the lighting pass reads its map with. Throws
    // std::invalid_argument for another number of lights or other shadow fields, changing nothing.
    void set_lights(std::span<const LightData> lights);

    // The scene whose surfaces cast the shadows. A light's map is marked out of date when the
    // instances whose bounds reach into its frustum, or their transforms, meshes (by
    // Scene::mesh_shapes) or places in the scene's buffers, differ from those of the last scene
    // given; the first scene marks every map whose frustum holds anything. Instances outside every
    // frustum change nothing.
    void set_scene(const Scene& scene);

    // Whether light k's map is out of date: it will be rendered by the next record().
    [[nodiscard]] bool out_of_date(std::size_t light) const { return out_of_date_.at(light); }

    // Whether recorded commands have moved the atlas out of VK_IMAGE_LAYOUT_UNDEFINED: false
    // until the first record(), and again after invalidate().
    [[nodiscard]] bool initialised() const { return initialised_; }

    // Records the rendering of every out-of-date map into a command buffer that is recording,
    // outside any rendering, and marks them up to date; returns how many it rendered. Maps that
    // are up to date are left as they are, and with none out of date it records nothing at all
    // (but for the first time, which moves the atlas into the layout below).
    // Before it, rendering waits for fragment shader reads of the atlas by earlier commands on
    // the queue, and so for their renderings of it; after it, the atlas is in
    // VK_IMAGE_LAYOUT_DEPTH_READ_ONLY_OPTIMAL, its writes visible to fragment shader reads of
    // later commands. The command buffer must be submitted, before any that a later record()
    // fills: the maps are up to date only once it has run. One that is dropped instead needs
    // invalidate(). Before set_scene, every map is rendered empty (nothing casts a shadow).
    std::size_t record(VkCommandBuffer commands);

    // What the atlas holds on the device is unknown: commands that record() filled were not
    // submitted (a failed submit, a frame thrown away). Marks every map out of date, so that the
    // next record() renders all of them again, from VK_IMAGE_LAYOUT_UNDEFINED.
    void invalidate();

    // How many maps record() has rendered since the atlas was made.
    [[nodiscard]] std::uint64_t maps_rendered() const { return maps_rendered_; }

    // The atlas for the lighting pass's lookups, which read texels without a sampler: in
    // VK_IMAGE_LAYOUT_DEPTH_READ_ONLY_OPTIMAL once record() has run.
    [[nodiscard]] VkImageView view() const { return view_; }

    // The atlas's memory, in bytes (its VMA allocation).
    [[nodiscard]] VkDeviceSize memory_bytes() const;

  private:
    const Device* device_ = nullptr;
    ShadowLayout layout_;
    std::vector<LightData> lights_;
    const Scene* scene_ = nullptr;
    std::vector<bool> out_of_date_;
    // Per light, what its map was rendered from: the instances in its frustum, with what makes
    // them cast the shadows they do (not their materials).
    struct Caster {
        std::uint32_t instance = 0;
        glm::mat4 transform{1.0f};
        MeshRange range;
        MeshShape shape;
        bool operator==(const Caster&) const = default;
    };
    std::vector<std::vector<Caster>> casters_;
    // Whether recorded commands have moved the atlas out of VK_IMAGE_LAYOUT_UNDEFINED.
    bool initialised_ = false;
    // The atlas's side in texels: one with no lights, so that the lighting pass has an image.
    [[nodiscard]] std::uint32_t side() const { return std::max(layout_.atlas_texels, 1u); }
    std::uint64_t maps_rendered_ = 0;

    VkImage image_ = VK_NULL_HANDLE;
    VmaAllocation allocation_ = VK_NULL_HANDLE;
    VkImageView view_ = VK_NULL_HANDLE;
    VkPipelineLayout pipeline_layout_ = VK_NULL_HANDLE;
    VkPipeline pipeline_ = VK_NULL_HANDLE;

    [[nodiscard]] std::vector<Caster> casters_of(std::size_t light) const;
    void create_pipeline();
    void destroy() noexcept;
};

} // namespace cs::gpu
