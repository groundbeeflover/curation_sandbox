// SPDX-License-Identifier: Apache-2.0
#pragma once

// Frames recorded, submitted and timed on the GPU
// -----------------------------------------------
// A render loop without a window, for benchmarks (cs-bench, blueprint section 9): the caller's
// function records each frame's commands, and the timer submits them to the device's queue with
// up to frames_in_flight frames in flight, as the app's render loop does, so that the CPU records
// one frame while the GPU draws the one before. Each frame's commands sit between two timestamp
// queries, which give its GPU time once it has finished.
//
// The timestamps are written at VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT: the first once every
// earlier command on the queue has finished, so a frame's GPU time leaves out the frame before
// it, and the second once the frame's own commands have finished. Commands after the first may
// start before it is written (a timestamp orders nothing after it), so a frame that overlaps the
// end of the one before can measure slightly short.

#include <cs/gpu/device.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <vector>

namespace cs::gpu {

// Owns a command pool with one command buffer and one fence per frame in flight, and a query
// pool of two timestamps per frame in flight, all made once. Destroy it before its Device, and
// before anything its frames use: the destructor waits for the frames in flight first, up to a
// minute, and then, if they have not finished (a hung device), for the whole device. submit() and
// wait() use the device's queue, so not while another thread uses that queue.
class FrameTimer {
  public:
    static constexpr std::uint32_t frames_in_flight = 2;

    // Records one frame's commands into a command buffer that is recording, outside any
    // rendering. It must not end the command buffer.
    using RecordFunction = std::function<void(VkCommandBuffer)>;

    // Throws std::runtime_error when the device's queue cannot write timestamps (its family's
    // timestampValidBits is 0), or on a Vulkan failure.
    explicit FrameTimer(const Device& device);
    ~FrameTimer();

    FrameTimer(const FrameTimer&) = delete;
    FrameTimer& operator=(const FrameTimer&) = delete;
    FrameTimer(FrameTimer&&) = delete;
    FrameTimer& operator=(FrameTimer&&) = delete;

    // Records a frame with record, between the two timestamps, and submits it. When
    // frames_in_flight frames are already in flight, it first waits for the oldest and reads its
    // GPU time. Throws std::runtime_error on a Vulkan failure or when that frame has not finished
    // within a minute. An exception thrown by record propagates before anything is submitted,
    // and the timer stays usable: the frame is not counted.
    void submit(const RecordFunction& record);

    // Waits for every frame in flight and reads their GPU times. Throws as submit() does.
    void wait();

    // The number of frames submitted, and the GPU time of each that has been waited for, in
    // seconds, in the order they were submitted: frame i's is gpu_times_s()[i]. After wait(),
    // every submitted frame's is there.
    [[nodiscard]] std::size_t submitted() const { return submitted_; }
    [[nodiscard]] const std::vector<double>& gpu_times_s() const { return gpu_times_s_; }

    // The tick of the device's timestamps (VkPhysicalDeviceLimits::timestampPeriod), in seconds.
    [[nodiscard]] double tick_s() const { return tick_s_; }

  private:
    struct Frame {
        VkCommandBuffer commands = VK_NULL_HANDLE;
        VkFence done = VK_NULL_HANDLE; // created signalled
        bool pending = false;          // submitted, and its time not yet read
    };

    VkDevice device_ = VK_NULL_HANDLE;
    VkQueue queue_ = VK_NULL_HANDLE;
    VkCommandPool pool_ = VK_NULL_HANDLE;
    VkQueryPool queries_ = VK_NULL_HANDLE; // timestamps 2 i and 2 i + 1 are frame i's
    std::array<Frame, frames_in_flight> frames_{};
    std::uint32_t next_ = 0; // the frame slot the next submit() uses
    double tick_s_ = 0.0;
    std::uint64_t mask_ = 0; // the timestamps' valid bits
    std::size_t submitted_ = 0;
    std::vector<double> gpu_times_s_;

    // Waits for the slot's frame, if it is pending, and appends its GPU time.
    void finish(std::uint32_t slot);
    void destroy() noexcept;
};

} // namespace cs::gpu
