// SPDX-License-Identifier: Apache-2.0

#include "cs/gpu/frame_timer.hpp"

#include "upload.hpp"

#include <array>
#include <stdexcept>
#include <vector>

namespace cs::gpu {

namespace {

using detail::check;
constexpr const char* who = "FrameTimer";

// A minute, as for every frame the gpu module waits for (offscreen.cpp): it only keeps a lost or
// hung device from blocking forever.
constexpr std::uint64_t frame_timeout_ns = 60'000'000'000;

constexpr std::uint32_t timestamps_per_frame = 2;

} // namespace

FrameTimer::FrameTimer(const Device& device) : device_(device.device()), queue_(device.queue()) {
    std::uint32_t family_count = 0;
    vkGetPhysicalDeviceQueueFamilyProperties(device.physical_device(), &family_count, nullptr);
    std::vector<VkQueueFamilyProperties> families(family_count);
    vkGetPhysicalDeviceQueueFamilyProperties(device.physical_device(), &family_count,
                                             families.data());
    const std::uint32_t valid_bits = device.queue_family() < family_count
                                         ? families[device.queue_family()].timestampValidBits
                                         : 0;
    if (valid_bits == 0)
        throw std::runtime_error("FrameTimer: the device's queue cannot write timestamps");
    mask_ = valid_bits >= 64 ? ~std::uint64_t{0} : (std::uint64_t{1} << valid_bits) - 1;
    VkPhysicalDeviceProperties properties{};
    vkGetPhysicalDeviceProperties(device.physical_device(), &properties);
    tick_s_ = static_cast<double>(properties.limits.timestampPeriod) * 1e-9;

    try {
        VkCommandPoolCreateInfo pool_info{};
        pool_info.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO;
        pool_info.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
        pool_info.queueFamilyIndex = device.queue_family();
        check(vkCreateCommandPool(device_, &pool_info, nullptr, &pool_),
              "creating the command pool", who);

        std::array<VkCommandBuffer, frames_in_flight> commands{};
        VkCommandBufferAllocateInfo allocate{};
        allocate.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
        allocate.commandPool = pool_;
        allocate.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
        allocate.commandBufferCount = frames_in_flight;
        check(vkAllocateCommandBuffers(device_, &allocate, commands.data()),
              "allocating the command buffers", who);

        VkFenceCreateInfo fence_info{};
        fence_info.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO;
        fence_info.flags = VK_FENCE_CREATE_SIGNALED_BIT;
        for (std::uint32_t i = 0; i < frames_in_flight; ++i) {
            frames_[i].commands = commands[i];
            check(vkCreateFence(device_, &fence_info, nullptr, &frames_[i].done),
                  "creating a fence", who);
        }

        VkQueryPoolCreateInfo query_info{};
        query_info.sType = VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO;
        query_info.queryType = VK_QUERY_TYPE_TIMESTAMP;
        query_info.queryCount = frames_in_flight * timestamps_per_frame;
        check(vkCreateQueryPool(device_, &query_info, nullptr, &queries_),
              "creating the query pool", who);
    } catch (...) {
        destroy();
        throw;
    }
}

FrameTimer::~FrameTimer() {
    destroy();
}

// Vulkan's destroy functions ignore VK_NULL_HANDLE, which a constructor that failed part way
// leaves behind.
void FrameTimer::destroy() noexcept {
    std::array<VkFence, frames_in_flight> pending{};
    std::uint32_t count = 0;
    for (const Frame& frame : frames_) {
        if (frame.pending)
            pending[count++] = frame.done;
    }
    // A frame still running when the wait gives up must finish before its command buffer, its
    // fence and what it draws with are freed.
    if (count > 0 &&
        vkWaitForFences(device_, count, pending.data(), VK_TRUE, frame_timeout_ns) != VK_SUCCESS)
        vkDeviceWaitIdle(device_);
    for (const Frame& frame : frames_)
        vkDestroyFence(device_, frame.done, nullptr);
    vkDestroyQueryPool(device_, queries_, nullptr);
    vkDestroyCommandPool(device_, pool_, nullptr); // frees the command buffers
}

void FrameTimer::finish(std::uint32_t slot) {
    Frame& frame = frames_[slot];
    if (!frame.pending)
        return;
    const VkResult waited = vkWaitForFences(device_, 1, &frame.done, VK_TRUE, frame_timeout_ns);
    if (waited == VK_TIMEOUT)
        throw std::runtime_error("FrameTimer: the GPU did not finish a frame within a minute");
    check(waited, "waiting for a frame", who);

    std::array<std::uint64_t, timestamps_per_frame> ticks{};
    check(vkGetQueryPoolResults(device_, queries_, slot * timestamps_per_frame,
                                timestamps_per_frame, sizeof(ticks), ticks.data(),
                                sizeof(std::uint64_t),
                                VK_QUERY_RESULT_64_BIT | VK_QUERY_RESULT_WAIT_BIT),
          "reading the timestamps", who);
    frame.pending = false;
    // Modulo the valid bits, so that a counter that wrapped between the two still subtracts.
    gpu_times_s_.push_back(static_cast<double>((ticks[1] - ticks[0]) & mask_) * tick_s_);
}

void FrameTimer::submit(const RecordFunction& record) {
    const std::uint32_t slot = next_;
    Frame& frame = frames_[slot];
    // The oldest frame in flight: its time is read before its queries are reset.
    finish(slot);

    // Resetting also ends a recording that an exception from record left open: such a frame is
    // not counted, and next_ stays on this slot.
    check(vkResetCommandBuffer(frame.commands, 0), "resetting a command buffer", who);
    VkCommandBufferBeginInfo begin{};
    begin.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
    begin.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    check(vkBeginCommandBuffer(frame.commands, &begin), "beginning a command buffer", who);
    const std::uint32_t first = slot * timestamps_per_frame;
    vkCmdResetQueryPool(frame.commands, queries_, first, timestamps_per_frame);
    vkCmdWriteTimestamp2(frame.commands, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, queries_, first);
    record(frame.commands);
    vkCmdWriteTimestamp2(frame.commands, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, queries_, first + 1);
    check(vkEndCommandBuffer(frame.commands), "ending a command buffer", who);

    check(vkResetFences(device_, 1, &frame.done), "resetting a fence", who);
    VkCommandBufferSubmitInfo command_info{};
    command_info.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_SUBMIT_INFO;
    command_info.commandBuffer = frame.commands;
    VkSubmitInfo2 submit_info{};
    submit_info.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO_2;
    submit_info.commandBufferInfoCount = 1;
    submit_info.pCommandBufferInfos = &command_info;
    // On a failure the frame is not pending, so nothing waits for its unsignalled fence; the next
    // submit() to this slot resets it again.
    check(vkQueueSubmit2(queue_, 1, &submit_info, frame.done), "submitting a frame", who);
    frame.pending = true;
    ++submitted_;
    next_ = (slot + 1) % frames_in_flight;
}

void FrameTimer::wait() {
    // Oldest first, so that the times stay in the order the frames were submitted.
    for (std::uint32_t i = 0; i < frames_in_flight; ++i)
        finish((next_ + i) % frames_in_flight);
}

} // namespace cs::gpu
