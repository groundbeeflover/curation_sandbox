// SPDX-License-Identifier: Apache-2.0

#include "cs/gpu/shadows.hpp"

#include "cs/gpu/pipeline.hpp"
#include "upload.hpp"

#include <glm/geometric.hpp>
#include <glm/mat4x4.hpp>
#include <glm/matrix.hpp>
#include <glm/vec4.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>
#include <span>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace cs::gpu {

namespace {

using detail::check;

constexpr const char* who = "ShadowAtlas";

// The smallest half-angle a map looks: a light lit only on its axis still gets a frustum.
constexpr double min_shadow_half_angle_rad = 1e-3;

// Texels kept between a lit point's projection and its tile's edge: the filter's reach (the
// texels floor(f) - 1 to floor(f) + 2, at most 2.5 texels from the projection), and one more.
constexpr double tile_margin_texels = shadow_filter_radius_texels + 1.0;

constexpr VkImageUsageFlags atlas_usage =
    VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
constexpr VkDeviceSize atlas_texel_bytes = 4;
constexpr VkImageSubresourceRange depth_range{VK_IMAGE_ASPECT_DEPTH_BIT, 0, 1, 0, 1};

// The shadow pass's push constants (shadow.slang's ShadowPush): 80 bytes.
struct ShadowPush {
    std::array<glm::vec4, 4> light_projection; // columns
    VkDeviceAddress vertices = 0;
    VkDeviceAddress instances = 0;
};
static_assert(sizeof(ShadowPush) == 80);
static_assert(offsetof(ShadowPush, vertices) == 64); // shadow.slang's offsets

std::uint32_t max_image_dimension(const Device& device) {
    VkPhysicalDeviceProperties properties{};
    vkGetPhysicalDeviceProperties(device.physical_device(), &properties);
    return properties.limits.maxImageDimension2D;
}

// The half extent of a light's map in x / z and y / z, from its tile's edge to its centre: the
// tile's half width in uv over shadow_scale.
double half_extent(const LightData& light, const ShadowLayout& layout) {
    return 0.5 * layout.tile_texels / layout.atlas_texels / light.shadow_scale;
}

glm::dvec3 fixture_point(const LightData& light, glm::dvec3 point_m) {
    const glm::dvec3 d = point_m - glm::dvec3(light.position_m);
    return {glm::dot(d, glm::dvec3(light.axis_x)), glm::dot(d, glm::dvec3(light.axis_y)),
            glm::dot(d, glm::dvec3(light.axis_z))};
}

// World to the light's clip space (shadow.slang), as columns: x and y over the half extent, z the
// near plane, w the distance along the beam.
std::array<glm::vec4, 4> light_projection(const LightData& light, const ShadowLayout& layout) {
    const double t = half_extent(light, layout);
    const glm::dvec3 p(light.position_m);
    const glm::dvec3 x(light.axis_x);
    const glm::dvec3 y(light.axis_y);
    const glm::dvec3 z(light.axis_z);
    const glm::dvec4 x_row(x / t, -glm::dot(x, p) / t);
    const glm::dvec4 y_row(y / t, -glm::dot(y, p) / t);
    const glm::dvec4 z_row(0.0, 0.0, 0.0, shadow_near_m);
    const glm::dvec4 w_row(z, -glm::dot(z, p));
    const glm::dmat4 m = glm::transpose(glm::dmat4(x_row, y_row, z_row, w_row));
    std::array<glm::vec4, 4> columns{};
    for (int c = 0; c < 4; ++c)
        columns[c] = glm::vec4(m[c]);
    return columns;
}

bool supports(VkPhysicalDevice physical_device, VkFormat format, VkFormatFeatureFlags features) {
    VkFormatProperties properties{};
    vkGetPhysicalDeviceFormatProperties(physical_device, format, &properties);
    return (properties.optimalTilingFeatures & features) == features;
}

} // namespace

// ---- Layout ------------------------------------------------------------------------------------

ShadowLayout shadow_layout(std::size_t light_count, std::uint32_t max_image_dimension) {
    if (light_count == 0)
        return {};
    std::uint64_t columns = 1;
    while (columns * columns < light_count)
        ++columns;
    const std::uint32_t side = std::min(max_shadow_atlas_texels, max_image_dimension);
    const std::uint64_t tile = std::min<std::uint64_t>(max_shadow_tile_texels, side / columns);
    if (tile < min_shadow_tile_texels)
        throw std::invalid_argument("shadow_layout: " + std::to_string(light_count) +
                                    " lights need tiles of " + std::to_string(tile) +
                                    " texels in an atlas of at most " + std::to_string(side) +
                                    ", fewer than " + std::to_string(min_shadow_tile_texels));
    return {static_cast<std::uint32_t>(columns), static_cast<std::uint32_t>(tile),
            static_cast<std::uint32_t>(columns * tile)};
}

void assign_shadow_maps(std::span<LightData> lights, const ShadowLayout& layout) {
    if (lights.size() > std::size_t{layout.columns} * layout.columns)
        throw std::invalid_argument("assign_shadow_maps: " + std::to_string(lights.size()) +
                                    " lights, and tiles for " +
                                    std::to_string(layout.columns * layout.columns));
    const double half_tile = 0.5 * layout.tile_texels;
    for (std::size_t k = 0; k < lights.size(); ++k) {
        LightData& light = lights[k];
        const double lit_rad = 2.0 * std::asin(std::clamp<double>(light.lit_end, 0.0, 1.0));
        const double extent =
            std::tan(std::clamp(lit_rad, min_shadow_half_angle_rad, max_shadow_half_angle_rad));
        // The map reaches tile_margin_texels beyond the extent on every side.
        const double map_half_extent = extent * half_tile / (half_tile - tile_margin_texels);
        const std::size_t column = k % layout.columns;
        const std::size_t row = k / layout.columns;
        light.shadow_centre =
            glm::vec2(static_cast<float>((static_cast<double>(column) + 0.5) * layout.tile_texels /
                                         layout.atlas_texels),
                      static_cast<float>((static_cast<double>(row) + 0.5) * layout.tile_texels /
                                         layout.atlas_texels));
        light.shadow_scale = static_cast<float>(half_tile / layout.atlas_texels / map_half_extent);
        light.shadow_extent = static_cast<float>(extent);
    }
}

double shadow_texel_m(const LightData& light, const ShadowLayout& layout, double distance_m) {
    return distance_m / (static_cast<double>(layout.atlas_texels) * light.shadow_scale);
}

double shadow_footprint_m(const LightData& light, const ShadowLayout& layout, glm::dvec3 point_m,
                          glm::dvec3 normal) {
    const glm::dvec3 to_light = glm::dvec3(light.position_m) - point_m;
    const double cos_incidence = glm::dot(glm::normalize(normal), glm::normalize(to_light));
    if (!(cos_incidence > 0.0))
        return std::numeric_limits<double>::infinity();
    const double distance_m = fixture_point(light, point_m).z;
    return shadow_footprint_texels * shadow_texel_m(light, layout, distance_m) / cos_incidence;
}

// ---- The atlas ---------------------------------------------------------------------------------

bool ShadowAtlas::Caster::operator==(const Caster& other) const {
    return instance == other.instance && transform == other.transform &&
           std::memcmp(&range, &other.range, sizeof range) == 0 && shape == other.shape;
}

ShadowAtlas::ShadowAtlas(const Device& device, const ShadowLayout& layout,
                         std::span<const LightData> lights)
    : device_(&device), layout_(layout), lights_(lights.begin(), lights.end()),
      out_of_date_(lights.size(), true), casters_(lights.size()) {
    if (layout != shadow_layout(lights.size(), max_image_dimension(device)))
        throw std::invalid_argument("ShadowAtlas: the layout is not shadow_layout's for " +
                                    std::to_string(lights.size()) + " lights on this device");
    const VkPhysicalDevice physical_device = device.physical_device();
    if (!supports(physical_device, depth_format,
                  VK_FORMAT_FEATURE_DEPTH_STENCIL_ATTACHMENT_BIT |
                      VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT))
        throw std::runtime_error("ShadowAtlas: the device cannot render to and sample D32_SFLOAT");
    // With no lights, one texel, so that the lighting pass has an image to bind.
    const std::uint32_t side = std::max(layout.atlas_texels, 1u);
    VkImageFormatProperties limits{};
    if (vkGetPhysicalDeviceImageFormatProperties(physical_device, depth_format, VK_IMAGE_TYPE_2D,
                                                 VK_IMAGE_TILING_OPTIMAL, atlas_usage, 0,
                                                 &limits) != VK_SUCCESS ||
        side > limits.maxExtent.width || side > limits.maxExtent.height ||
        VkDeviceSize{side} * side > limits.maxResourceSize / atlas_texel_bytes)
        throw std::runtime_error("ShadowAtlas: the device cannot make a " + std::to_string(side) +
                                 "-texel depth atlas");

    try {
        VkImageCreateInfo info{};
        info.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
        info.imageType = VK_IMAGE_TYPE_2D;
        info.format = depth_format;
        info.extent = {side, side, 1};
        info.mipLevels = 1;
        info.arrayLayers = 1;
        info.samples = VK_SAMPLE_COUNT_1_BIT;
        info.tiling = VK_IMAGE_TILING_OPTIMAL;
        info.usage = atlas_usage;
        info.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
        info.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
        VmaAllocationCreateInfo allocation_info{};
        allocation_info.usage = VMA_MEMORY_USAGE_AUTO_PREFER_DEVICE;
        check(vmaCreateImage(device.allocator(), &info, &allocation_info, &image_, &allocation_,
                             nullptr),
              "allocating the atlas", who);

        VkImageViewCreateInfo view_info{};
        view_info.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
        view_info.image = image_;
        view_info.viewType = VK_IMAGE_VIEW_TYPE_2D;
        view_info.format = depth_format;
        view_info.subresourceRange = depth_range;
        check(vkCreateImageView(device.device(), &view_info, nullptr, &view_),
              "creating the atlas's view", who);
        create_pipeline();
    } catch (...) {
        destroy();
        throw;
    }
}

ShadowAtlas::~ShadowAtlas() {
    destroy();
}

void ShadowAtlas::destroy() noexcept {
    const VkDevice device = device_->device();
    vkDestroyPipeline(device, pipeline_, nullptr);
    vkDestroyPipelineLayout(device, pipeline_layout_, nullptr);
    vkDestroyImageView(device, view_, nullptr);
    if (image_ != VK_NULL_HANDLE)
        vmaDestroyImage(device_->allocator(), image_, allocation_);
}

void ShadowAtlas::create_pipeline() {
    const VkDevice device = device_->device();
    const VkPushConstantRange push_range{VK_SHADER_STAGE_VERTEX_BIT, 0, sizeof(ShadowPush)};
    VkPipelineLayoutCreateInfo layout_info{};
    layout_info.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
    layout_info.pushConstantRangeCount = 1;
    layout_info.pPushConstantRanges = &push_range;
    check(vkCreatePipelineLayout(device, &layout_info, nullptr, &pipeline_layout_),
          "creating the pipeline layout", who);

    const std::span<const std::uint32_t> spirv = shader_spirv("shadow");
    VkShaderModuleCreateInfo module_info{};
    module_info.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO;
    module_info.codeSize = spirv.size_bytes();
    module_info.pCode = spirv.data();
    VkShaderModule module = VK_NULL_HANDLE;
    check(vkCreateShaderModule(device, &module_info, nullptr, &module),
          "creating the shader module", who);

    // Depth only: a vertex shader and no fragment shader.
    VkPipelineShaderStageCreateInfo stage{};
    stage.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    stage.stage = VK_SHADER_STAGE_VERTEX_BIT;
    stage.module = module;
    stage.pName = "shadow_vertex";

    VkPipelineVertexInputStateCreateInfo vertex_input{};
    vertex_input.sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO;
    VkPipelineInputAssemblyStateCreateInfo input_assembly{};
    input_assembly.sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO;
    input_assembly.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
    VkPipelineViewportStateCreateInfo viewport{};
    viewport.sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO;
    viewport.viewportCount = 1;
    viewport.scissorCount = 1;
    // Both sides of every triangle cast a shadow, as in the engine.
    VkPipelineRasterizationStateCreateInfo rasterization{};
    rasterization.sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO;
    rasterization.polygonMode = VK_POLYGON_MODE_FILL;
    rasterization.cullMode = VK_CULL_MODE_NONE;
    rasterization.frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE;
    rasterization.lineWidth = 1.0f;
    VkPipelineMultisampleStateCreateInfo multisample{};
    multisample.sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO;
    multisample.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;
    // Reversed depth: nearer is greater.
    VkPipelineDepthStencilStateCreateInfo depth{};
    depth.sType = VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO;
    depth.depthTestEnable = VK_TRUE;
    depth.depthWriteEnable = VK_TRUE;
    depth.depthCompareOp = VK_COMPARE_OP_GREATER;
    VkPipelineColorBlendStateCreateInfo blend{};
    blend.sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO;
    constexpr std::array dynamic_states{VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR};
    VkPipelineDynamicStateCreateInfo dynamic{};
    dynamic.sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO;
    dynamic.dynamicStateCount = static_cast<std::uint32_t>(dynamic_states.size());
    dynamic.pDynamicStates = dynamic_states.data();
    VkPipelineRenderingCreateInfo rendering{};
    rendering.sType = VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO;
    rendering.depthAttachmentFormat = depth_format;

    VkGraphicsPipelineCreateInfo pipeline_info{};
    pipeline_info.sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO;
    pipeline_info.pNext = &rendering;
    pipeline_info.stageCount = 1;
    pipeline_info.pStages = &stage;
    pipeline_info.pVertexInputState = &vertex_input;
    pipeline_info.pInputAssemblyState = &input_assembly;
    pipeline_info.pViewportState = &viewport;
    pipeline_info.pRasterizationState = &rasterization;
    pipeline_info.pMultisampleState = &multisample;
    pipeline_info.pDepthStencilState = &depth;
    pipeline_info.pColorBlendState = &blend;
    pipeline_info.pDynamicState = &dynamic;
    pipeline_info.layout = pipeline_layout_;
    const VkResult result =
        vkCreateGraphicsPipelines(device, VK_NULL_HANDLE, 1, &pipeline_info, nullptr, &pipeline_);
    vkDestroyShaderModule(device, module, nullptr);
    check(result, "creating the pipeline", who);
}

VkDeviceSize ShadowAtlas::memory_bytes() const {
    VmaAllocationInfo info{};
    vmaGetAllocationInfo(device_->allocator(), allocation_, &info);
    return info.size;
}

// The instances whose bounds reach into the light's frustum: those not wholly outside one of its
// planes (near, and the four sides of its map). Conservative: a box beside a corner of the
// frustum counts.
std::vector<ShadowAtlas::Caster> ShadowAtlas::casters_of(std::size_t light) const {
    std::vector<Caster> casters;
    if (scene_ == nullptr)
        return casters;
    const LightData& data = lights_[light];
    if (!(data.shadow_scale > 0.0f))
        return casters;
    const double t = half_extent(data, layout_);
    const std::span<const InstanceData> instances = scene_->instance_data();
    const std::span<const MeshRange> ranges = scene_->meshes();
    const std::span<const MeshShape> shapes = scene_->mesh_shapes();
    for (std::uint32_t i = 0; i < instances.size(); ++i) {
        const InstanceData& instance = instances[i];
        const MeshRange& range = ranges[instance.mesh];
        const MeshShape& shape = shapes[instance.mesh];
        if (range.index_count == 0 || !(shape.min_m.x <= shape.max_m.x))
            continue;
        // How many of the box's corners lie outside each plane: near, +x, -x, +y, -y.
        std::array<int, 5> outside{};
        for (int c = 0; c < 8; ++c) {
            const glm::dvec3 corner((c & 1) ? shape.max_m.x : shape.min_m.x,
                                    (c & 2) ? shape.max_m.y : shape.min_m.y,
                                    (c & 4) ? shape.max_m.z : shape.min_m.z);
            const glm::dvec3 world_m =
                glm::dvec3(glm::dmat4(instance.transform) * glm::dvec4(corner, 1.0));
            const glm::dvec3 p = fixture_point(data, world_m);
            outside[0] += p.z < shadow_near_m;
            outside[1] += p.x > t * p.z;
            outside[2] += -p.x > t * p.z;
            outside[3] += p.y > t * p.z;
            outside[4] += -p.y > t * p.z;
        }
        if (std::find(outside.begin(), outside.end(), 8) != outside.end())
            continue;
        casters.push_back({i, instance.transform, range, shape});
    }
    return casters;
}

void ShadowAtlas::set_lights(std::span<const LightData> lights) {
    if (lights.size() != lights_.size())
        throw std::invalid_argument("ShadowAtlas::set_lights: " + std::to_string(lights.size()) +
                                    " lights for an atlas of " + std::to_string(lights_.size()));
    for (std::size_t k = 0; k < lights.size(); ++k) {
        if (std::memcmp(&lights[k], &lights_[k], sizeof(LightData)) == 0)
            continue;
        lights_[k] = lights[k];
        casters_[k] = casters_of(k);
        out_of_date_[k] = true;
    }
}

void ShadowAtlas::set_scene(const Scene& scene) {
    scene_ = &scene;
    for (std::size_t k = 0; k < lights_.size(); ++k) {
        std::vector<Caster> casters = casters_of(k);
        if (casters == casters_[k])
            continue;
        casters_[k] = std::move(casters);
        out_of_date_[k] = true;
    }
}

std::size_t ShadowAtlas::record(VkCommandBuffer commands) {
    std::vector<std::size_t> stale;
    for (std::size_t k = 0; k < out_of_date_.size(); ++k) {
        if (out_of_date_[k])
            stale.push_back(k);
    }
    if (stale.empty() && initialised_)
        return 0;

    // After the lighting pass's reads of earlier frames; the first time, from nothing.
    constexpr VkPipelineStageFlags2 depth_stages =
        VK_PIPELINE_STAGE_2_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT;
    VkImageMemoryBarrier2 to_attachment = detail::image_barrier(
        image_, 0, 1,
        initialised_ ? detail::Access{VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, VK_ACCESS_2_NONE}
                     : detail::Access{},
        {depth_stages, VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_READ_BIT |
                           VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT},
        initialised_ ? VK_IMAGE_LAYOUT_DEPTH_READ_ONLY_OPTIMAL : VK_IMAGE_LAYOUT_UNDEFINED,
        VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL);
    to_attachment.subresourceRange = depth_range;
    detail::record_barriers(commands, {}, std::span(&to_attachment, 1));

    VkRenderingAttachmentInfo depth{};
    depth.sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO;
    depth.imageView = view_;
    depth.imageLayout = VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL;
    depth.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR; // to 0: nothing, infinitely far
    depth.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    VkRenderingInfo rendering{};
    rendering.sType = VK_STRUCTURE_TYPE_RENDERING_INFO;
    rendering.layerCount = 1;
    rendering.pDepthAttachment = &depth;

    if (!initialised_) {
        // The whole atlas cleared once, so that no texel is ever undefined.
        const std::uint32_t side = std::max(layout_.atlas_texels, 1u);
        rendering.renderArea = {{0, 0}, {side, side}};
        vkCmdBeginRendering(commands, &rendering);
        vkCmdEndRendering(commands);
        initialised_ = true;
        // The tiles below clear and write the same texels again.
        VkMemoryBarrier2 cleared{};
        cleared.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER_2;
        cleared.srcStageMask = depth_stages;
        cleared.srcAccessMask = VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
        cleared.dstStageMask = depth_stages;
        cleared.dstAccessMask = VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_READ_BIT |
                                VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
        detail::record_barriers(commands, std::span(&cleared, 1), {});
    }

    ShadowPush push{};
    const SceneBuffer* indices = nullptr;
    if (scene_ != nullptr) {
        push.vertices = scene_->vertices().address;
        push.instances = scene_->instances().address;
        indices = &scene_->indices();
    }
    for (const std::size_t k : stale) {
        const std::uint32_t x =
            static_cast<std::uint32_t>(k % layout_.columns) * layout_.tile_texels;
        const std::uint32_t y =
            static_cast<std::uint32_t>(k / layout_.columns) * layout_.tile_texels;
        rendering.renderArea = {{static_cast<std::int32_t>(x), static_cast<std::int32_t>(y)},
                                {layout_.tile_texels, layout_.tile_texels}};
        vkCmdBeginRendering(commands, &rendering);
        const std::vector<Caster>& casters = casters_[k];
        if (!casters.empty() && indices != nullptr && indices->buffer != VK_NULL_HANDLE) {
            const auto tile = static_cast<float>(layout_.tile_texels);
            const VkViewport viewport{
                static_cast<float>(x), static_cast<float>(y), tile, tile, 0.0f, 1.0f};
            vkCmdSetViewport(commands, 0, 1, &viewport);
            vkCmdSetScissor(commands, 0, 1, &rendering.renderArea);
            vkCmdBindPipeline(commands, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline_);
            push.light_projection = light_projection(lights_[k], layout_);
            vkCmdPushConstants(commands, pipeline_layout_, VK_SHADER_STAGE_VERTEX_BIT, 0,
                               sizeof(push), &push);
            vkCmdBindIndexBuffer(commands, indices->buffer, 0, VK_INDEX_TYPE_UINT32);
            for (const Caster& caster : casters) {
                vkCmdDrawIndexed(commands, caster.range.index_count, 1, caster.range.first_index,
                                 static_cast<std::int32_t>(caster.range.first_vertex),
                                 caster.instance);
            }
        }
        vkCmdEndRendering(commands);
        out_of_date_[k] = false;
    }
    maps_rendered_ += stale.size();

    // For the lighting pass's reads.
    VkImageMemoryBarrier2 to_readers = detail::image_barrier(
        image_, 0, 1, {depth_stages, VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT},
        {VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, VK_ACCESS_2_SHADER_SAMPLED_READ_BIT},
        VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_DEPTH_READ_ONLY_OPTIMAL);
    to_readers.subresourceRange = depth_range;
    detail::record_barriers(commands, {}, std::span(&to_readers, 1));
    return stale.size();
}

} // namespace cs::gpu
