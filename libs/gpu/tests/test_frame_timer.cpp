// SPDX-License-Identifier: Apache-2.0

// Frames recorded, submitted and timed on the GPU (frame_timer.hpp), for cs-bench: issue #83
// (M1-28), whose Touches grew into libs/gpu in the owner's comment: frames recorded by a caller's
// function between two timestamp queries, two in flight as in an app's render loop, each frame's
// GPU time read once it has finished.
//
// The frames here record vkCmdFillBuffer into buffers made with the device's VMA allocator: small
// host-visible ones that say which frames ran, and in which order, and a large device-local one
// for GPU work long enough to measure. Every fill follows a barrier from every earlier transfer
// write on the queue, so that fills of the same buffer by successive frames are ordered, and
// fills that the host reads are followed by a barrier to host reads.
//
// The timing checks are loose on purpose, so that they cannot be flaky on lavapipe or under the
// sanitizers: a GPU time is finite and not negative, and one of substantial work is above zero.
// There is no upper bound, and no comparison between two frames' times.
//
// Every test that needs a device starts with make_device() (gpu_test.hpp): without a Vulkan
// device it skips, and with CS_REQUIRE_GPU=1 it fails. The harness (main.cpp) fails the running
// test on any validation warning or error, so every test here is also validation-clean. Buffers
// are declared after the device and before the timer, so they outlive the frames that use them.

#include "gpu_test.hpp"

#include <cs/gpu/device.hpp>
#include <cs/gpu/frame_timer.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_exception.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <memory>
#include <stdexcept>
#include <vector>

using Catch::Matchers::Message;
using Catch::Matchers::WithinRel;
using cs::gpu::Device;
using cs::gpu::FrameTimer;
using cs::gpu::test::make_device;

namespace {

constexpr std::size_t frames_in_flight = FrameTimer::frames_in_flight;

constexpr VkDeviceSize word_bytes = sizeof(std::uint32_t);

// What the host writes into a buffer before any frame: a value no frame writes.
constexpr std::uint32_t sentinel = 0xDEADBEEFu;
// What a failing record function records before it throws, which must never reach the GPU.
constexpr std::uint32_t thrown_value = 0xBAD0BAD0u;

// What frame i writes: distinct for every frame, and never the sentinel or thrown_value.
std::uint32_t frame_value(std::size_t frame) {
    return 0xC0DE0000u + static_cast<std::uint32_t>(frame);
}

// More frames than frames_in_flight, so that every slot is used more than once, and an odd
// number, so that the last frame does not use the first slot.
constexpr std::size_t many_frames = 7;
static_assert(many_frames > 2 * FrameTimer::frames_in_flight);

// The words the first frame fills, in the test that checks that a frame's commands run.
constexpr std::size_t filled_words = 4;

// Substantial GPU work: heavy_fills fills of a heavy_bytes buffer, each after the one before.
// 4 x 32 MiB = 128 MiB written takes tens of microseconds even at 3 TB/s, about the fastest GPU
// memory there is, and milliseconds on lavapipe; a timestamp tick is 1 ns on lavapipe and at most
// tens of nanoseconds on current GPUs, so such a frame lasts hundreds of ticks or more. 32 MiB is
// far below Vulkan's minimum maxBufferSize and maxMemoryAllocationSize (1 GiB).
constexpr VkDeviceSize heavy_bytes = VkDeviceSize{32} * 1024 * 1024;
constexpr std::uint32_t heavy_fills = 4;

// An exception type of the test's own, so that a check that it propagated cannot be passed by an
// exception of the timer's (std::runtime_error on a Vulkan failure).
class RecordFailure : public std::runtime_error {
  public:
    using std::runtime_error::runtime_error;
};

// ---- Buffers -----------------------------------------------------------------------------------

// A buffer that frames fill, from the device's VMA allocator, freed with the object: host-visible
// and mapped, of 32-bit words the host sets and reads back, or device-local, for GPU work that
// nobody reads.
class Buffer {
  public:
    enum class Access { device, host };

    Buffer(const Device& device, VkDeviceSize size_bytes, Access access)
        : allocator_(device.allocator()), size_bytes_(size_bytes) {
        VkBufferCreateInfo info{};
        info.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
        info.size = size_bytes;
        info.usage = VK_BUFFER_USAGE_TRANSFER_DST_BIT; // vkCmdFillBuffer's destination
        info.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
        VmaAllocationCreateInfo allocation_info{};
        allocation_info.usage = VMA_MEMORY_USAGE_AUTO;
        if (access == Access::host) {
            allocation_info.flags =
                VMA_ALLOCATION_CREATE_HOST_ACCESS_RANDOM_BIT | VMA_ALLOCATION_CREATE_MAPPED_BIT;
        }
        VmaAllocationInfo allocated{};
        REQUIRE(vmaCreateBuffer(allocator_, &info, &allocation_info, &buffer_, &allocation_,
                                &allocated) == VK_SUCCESS);
        data_ = static_cast<std::byte*>(allocated.pMappedData);
        if (access == Access::host && data_ == nullptr) {
            vmaDestroyBuffer(allocator_, buffer_, allocation_);
            FAIL("VMA did not map a host-visible buffer");
        }
    }
    ~Buffer() { vmaDestroyBuffer(allocator_, buffer_, allocation_); }
    Buffer(const Buffer&) = delete;
    Buffer& operator=(const Buffer&) = delete;

    [[nodiscard]] VkBuffer buffer() const { return buffer_; }

    // Host-visible only: every word set to value, and flushed, before the frames that read it are
    // submitted (a submission makes earlier, flushed host writes visible to the device).
    void set_all(std::uint32_t value) const {
        REQUIRE(data_ != nullptr);
        for (std::size_t i = 0; i < words(); ++i) {
            std::memcpy(data_ + i * word_bytes, &value, sizeof value);
        }
        REQUIRE(vmaFlushAllocation(allocator_, allocation_, 0, VK_WHOLE_SIZE) == VK_SUCCESS);
    }

    // Host-visible only: every word, once the frames that wrote them have been waited for.
    [[nodiscard]] std::vector<std::uint32_t> read() const {
        REQUIRE(data_ != nullptr);
        REQUIRE(vmaInvalidateAllocation(allocator_, allocation_, 0, VK_WHOLE_SIZE) == VK_SUCCESS);
        std::vector<std::uint32_t> values(words());
        std::memcpy(values.data(), data_, values.size() * word_bytes);
        return values;
    }

  private:
    VmaAllocator allocator_ = VK_NULL_HANDLE;
    VkBuffer buffer_ = VK_NULL_HANDLE;
    VmaAllocation allocation_ = VK_NULL_HANDLE;
    VkDeviceSize size_bytes_ = 0;
    std::byte* data_ = nullptr;

    [[nodiscard]] std::size_t words() const {
        return static_cast<std::size_t>(size_bytes_ / word_bytes);
    }
};

// A host-visible buffer of `count` words, each set to the sentinel.
std::unique_ptr<Buffer> word_buffer(const Device& gpu, std::size_t count) {
    auto buffer = std::make_unique<Buffer>(gpu, static_cast<VkDeviceSize>(count) * word_bytes,
                                           Buffer::Access::host);
    buffer->set_all(sentinel);
    return buffer;
}

// ---- Commands ----------------------------------------------------------------------------------

void memory_barrier(VkCommandBuffer commands, VkPipelineStageFlags2 src_stages,
                    VkAccessFlags2 src_accesses, VkPipelineStageFlags2 dst_stages,
                    VkAccessFlags2 dst_accesses) {
    VkMemoryBarrier2 barrier{};
    barrier.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER_2;
    barrier.srcStageMask = src_stages;
    barrier.srcAccessMask = src_accesses;
    barrier.dstStageMask = dst_stages;
    barrier.dstAccessMask = dst_accesses;
    VkDependencyInfo dependency{};
    dependency.sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO;
    dependency.memoryBarrierCount = 1;
    dependency.pMemoryBarriers = &barrier;
    vkCmdPipelineBarrier2(commands, &dependency);
}

// Orders the transfer writes after it after every transfer write before it on the queue, this
// frame's and earlier frames' (a barrier's first scope is everything earlier in submission
// order). vkCmdFillBuffer is a transfer command, a clear (VK_PIPELINE_STAGE_2_CLEAR_BIT), which
// ALL_TRANSFER includes.
void after_transfer_writes(VkCommandBuffer commands) {
    memory_barrier(commands, VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT,
                   VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT);
}

// Makes the transfer writes before it visible to host reads, which follow the frame's fence.
void transfer_writes_to_host(VkCommandBuffer commands) {
    memory_barrier(commands, VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT,
                   VK_PIPELINE_STAGE_2_HOST_BIT, VK_ACCESS_2_HOST_READ_BIT);
}

// Fills `count` words of a host-visible buffer from word `first` with value, after every earlier
// transfer write, visible to the host once the frame has finished.
void fill_words(VkCommandBuffer commands, const Buffer& buffer, std::size_t first,
                std::size_t count, std::uint32_t value) {
    after_transfer_writes(commands);
    vkCmdFillBuffer(commands, buffer.buffer(), static_cast<VkDeviceSize>(first) * word_bytes,
                    static_cast<VkDeviceSize>(count) * word_bytes, value);
    transfer_writes_to_host(commands);
}

void fill_word(VkCommandBuffer commands, const Buffer& buffer, std::size_t index,
               std::uint32_t value) {
    fill_words(commands, buffer, index, 1, value);
}

// Substantial GPU work: heavy_fills fills of the whole heavy buffer, each with another value and
// after the one before.
void heavy_work(VkCommandBuffer commands, const Buffer& heavy) {
    for (std::uint32_t i = 0; i < heavy_fills; ++i) {
        after_transfer_writes(commands);
        vkCmdFillBuffer(commands, heavy.buffer(), 0, VK_WHOLE_SIZE, 0x01010101u * (i + 1));
    }
}

std::unique_ptr<Buffer> heavy_buffer(const Device& gpu) {
    return std::make_unique<Buffer>(gpu, heavy_bytes, Buffer::Access::device);
}

// ---- Devices and times -------------------------------------------------------------------------

// The timestampValidBits of the device's queue family: 0 when its queue cannot write timestamps.
std::uint32_t timestamp_valid_bits(const Device& gpu) {
    std::uint32_t count = 0;
    vkGetPhysicalDeviceQueueFamilyProperties(gpu.physical_device(), &count, nullptr);
    std::vector<VkQueueFamilyProperties> families(count);
    vkGetPhysicalDeviceQueueFamilyProperties(gpu.physical_device(), &count, families.data());
    REQUIRE(gpu.queue_family() < count);
    return families[gpu.queue_family()].timestampValidBits;
}

// A timer needs a queue that writes timestamps; on one that cannot, the constructor throws (the
// first test checks that), and the tests that time frames skip, saying why.
void require_timestamps(const Device& gpu) {
    if (timestamp_valid_bits(gpu) == 0) {
        SKIP("the device's queue cannot write timestamps (timestampValidBits is 0)");
    }
}

// A frame's GPU time is a duration: finite and not negative.
void check_times(const std::vector<double>& times) {
    for (std::size_t i = 0; i < times.size(); ++i) {
        CAPTURE(i, times[i]);
        CHECK(std::isfinite(times[i]));
        CHECK(times[i] >= 0.0);
    }
}

// The first `count` times of `times`, to compare a prefix read earlier.
std::vector<double> first_times(const std::vector<double>& times, std::size_t count) {
    REQUIRE(times.size() >= count);
    return {times.begin(), times.begin() + static_cast<std::ptrdiff_t>(count)};
}

} // namespace

// ---- Header: made once per device, with the device's timestamp tick ---------------------------

TEST_CASE("frame timer: a new timer has submitted nothing, and its tick is the device's "
          "timestampPeriod in seconds",
          "[gpu]") {
    // The owner's comment on #83: two frames in flight, as in an app's render loop.
    STATIC_CHECK(FrameTimer::frames_in_flight == 2);

    const std::unique_ptr<Device> gpu = make_device();
    if (timestamp_valid_bits(*gpu) == 0) {
        // Header: the constructor throws std::runtime_error when the queue cannot write
        // timestamps. No device the project targets is like this; lavapipe has 64 valid bits.
        CHECK_THROWS_AS(FrameTimer{*gpu}, std::runtime_error);
        return;
    }

    const FrameTimer timer{*gpu};
    CHECK(timer.submitted() == 0);
    CHECK(timer.gpu_times_s().empty());

    VkPhysicalDeviceProperties properties{};
    vkGetPhysicalDeviceProperties(gpu->physical_device(), &properties);
    const double period_s = static_cast<double>(properties.limits.timestampPeriod) * 1e-9;
    const double tick_s = timer.tick_s();
    CAPTURE(properties.limits.timestampPeriod, tick_s);
    CHECK(std::isfinite(tick_s));
    CHECK(tick_s > 0.0);
    // timestampPeriod is nanoseconds per tick, a float. Relative 1e-6 allows the conversion to
    // seconds in float (rounding about 6e-8) or in double, and still fails a wrong unit, which is
    // off by a factor of at least 1000.
    CHECK_THAT(tick_s, WithinRel(period_s, 1e-6));
}

// ---- Issue #83 comment: frames recorded by a caller's function, submitted and timed -----------

TEST_CASE("frame timer: a frame's recorded commands run, and have finished after wait()", "[gpu]") {
    const std::unique_ptr<Device> gpu = make_device();
    require_timestamps(*gpu);
    const std::unique_ptr<Buffer> buffer = word_buffer(*gpu, filled_words);
    FrameTimer timer{*gpu};

    timer.submit([&buffer](VkCommandBuffer commands) {
        fill_words(commands, *buffer, 0, filled_words, frame_value(0));
    });
    timer.wait();

    CHECK(timer.submitted() == 1);
    REQUIRE(timer.gpu_times_s().size() == 1);
    check_times(timer.gpu_times_s());
    // The sentinel was there before the frame: each word now holding the frame's value means the
    // recorded fill was submitted and had finished when wait() returned.
    const std::vector<std::uint32_t> values = buffer->read();
    for (std::size_t i = 0; i < filled_words; ++i) {
        CAPTURE(i, values[i]);
        CHECK(values[i] == frame_value(0));
    }
}

TEST_CASE("frame timer: submit() calls record exactly once, with a command buffer, and "
          "submitted() counts the frames",
          "[gpu]") {
    const std::unique_ptr<Device> gpu = make_device();
    require_timestamps(*gpu);
    FrameTimer timer{*gpu};

    std::vector<VkCommandBuffer> given;
    for (std::size_t i = 0; i < many_frames; ++i) {
        int calls = 0;
        VkCommandBuffer commands = VK_NULL_HANDLE;
        timer.submit([&calls, &commands](VkCommandBuffer c) {
            ++calls;
            commands = c;
        });
        CAPTURE(i);
        CHECK(calls == 1); // record runs within submit(), once
        CHECK(commands != VK_NULL_HANDLE);
        CHECK(timer.submitted() == i + 1);
        given.push_back(commands);
    }

    SECTION("at most frames_in_flight command buffers, made once, and consecutive frames, both "
            "in flight, record into different ones") {
        // Header: one command buffer per frame in flight, all made once.
        std::vector<VkCommandBuffer> distinct;
        for (const VkCommandBuffer commands : given) {
            if (std::find(distinct.begin(), distinct.end(), commands) == distinct.end()) {
                distinct.push_back(commands);
            }
        }
        CHECK(distinct.size() <= frames_in_flight);
        // When frame i is recorded, frame i - 1 is still in flight (submit() waits only when
        // frames_in_flight frames are), and a pending command buffer cannot be recorded again.
        for (std::size_t i = 1; i < many_frames; ++i) {
            CAPTURE(i);
            CHECK(given[i] != given[i - 1]);
        }
    }

    timer.wait();
    CHECK(timer.submitted() == many_frames);
    CHECK(timer.gpu_times_s().size() == many_frames);
}

TEST_CASE("frame timer: with more frames than frames_in_flight, every frame's GPU time arrives, "
          "in submission order",
          "[gpu]") {
    const std::unique_ptr<Device> gpu = make_device();
    require_timestamps(*gpu);
    // Word i is frame i's own; word many_frames is written by every frame, so it ends with the
    // value of the frame that ran last.
    const std::unique_ptr<Buffer> buffer = word_buffer(*gpu, many_frames + 1);
    FrameTimer timer{*gpu};

    std::vector<double> earlier; // the times read before this submit
    for (std::size_t i = 0; i < many_frames; ++i) {
        timer.submit([&buffer, i](VkCommandBuffer commands) {
            fill_word(commands, *buffer, i, frame_value(i));
            fill_word(commands, *buffer, many_frames, frame_value(i));
        });
        const std::size_t submitted = i + 1;
        CAPTURE(submitted);
        CHECK(timer.submitted() == submitted);

        // Header: when frames_in_flight frames are in flight, submit() first waits for the oldest
        // and reads its time. With no wait() between, frames_in_flight frames are in flight
        // before each submit from the (frames_in_flight + 1)-th on, so after the n-th submit the
        // times of the n - frames_in_flight oldest frames have been read, and none before.
        const std::vector<double>& times = timer.gpu_times_s();
        const std::size_t waited_for =
            submitted > frames_in_flight ? submitted - frames_in_flight : 0;
        CHECK(times.size() == waited_for);
        check_times(times);
        // Frame i's time is times[i]: a time once read stays where it is, and later frames' come
        // after it.
        CHECK(first_times(times, earlier.size()) == earlier);
        earlier = times;
    }

    timer.wait();
    CHECK(timer.submitted() == many_frames);
    const std::vector<double>& times = timer.gpu_times_s();
    REQUIRE(times.size() == many_frames);
    check_times(times);
    CHECK(first_times(times, earlier.size()) == earlier);

    // Every frame ran, the slots' command buffers recorded afresh each time, and the frames ran
    // in the order they were submitted: the shared word holds the last frame's value.
    const std::vector<std::uint32_t> values = buffer->read();
    for (std::size_t i = 0; i < many_frames; ++i) {
        CAPTURE(i, values[i]);
        CHECK(values[i] == frame_value(i));
    }
    CHECK(values[many_frames] == frame_value(many_frames - 1));
}

TEST_CASE("frame timer: an empty frame, recording no commands, has a GPU time, finite and not "
          "negative",
          "[gpu]") {
    const std::unique_ptr<Device> gpu = make_device();
    require_timestamps(*gpu);
    FrameTimer timer{*gpu};

    constexpr std::size_t frames = frames_in_flight + 1;
    for (std::size_t i = 0; i < frames; ++i) {
        timer.submit([](VkCommandBuffer) {});
    }
    timer.wait();

    CHECK(timer.submitted() == frames);
    CHECK(timer.gpu_times_s().size() == frames);
    check_times(timer.gpu_times_s());
}

// Loose on purpose: above zero, no upper bound, no comparison with another frame (see the top).
TEST_CASE("frame timer: a frame doing substantial GPU work has a GPU time greater than zero",
          "[gpu]") {
    const std::unique_ptr<Device> gpu = make_device();
    require_timestamps(*gpu);
    const std::unique_ptr<Buffer> heavy = heavy_buffer(*gpu);
    FrameTimer timer{*gpu};

    std::size_t frames = 0;
    SECTION("one frame alone") {
        frames = 1;
    }
    SECTION("frames_in_flight + 1 frames, the later ones submitted while others are in flight") {
        // Each frame's fills wait for the frame before's (after_transfer_writes), so even a frame
        // that overlaps the end of the one before, and measures slightly short (header), spends
        // its whole heavy work between its two timestamps.
        frames = frames_in_flight + 1;
    }

    for (std::size_t i = 0; i < frames; ++i) {
        timer.submit([&heavy](VkCommandBuffer commands) { heavy_work(commands, *heavy); });
    }
    timer.wait();

    const std::vector<double>& times = timer.gpu_times_s();
    REQUIRE(times.size() == frames);
    check_times(times);
    for (std::size_t i = 0; i < frames; ++i) {
        CAPTURE(i, times[i], timer.tick_s());
        CHECK(times[i] > 0.0);
    }
}

// ---- Header: an exception from record propagates, uncounted, and the timer stays usable --------

TEST_CASE("frame timer: an exception from record propagates from submit(), the frame is neither "
          "submitted nor counted, and the timer stays usable",
          "[gpu]") {
    const std::unique_ptr<Device> gpu = make_device();
    require_timestamps(*gpu);
    // Word 0 is written only by the failing record function, so it keeps the sentinel unless
    // something it recorded reaches the GPU; word 1 is the good frames'.
    const std::unique_ptr<Buffer> buffer = word_buffer(*gpu, 2);
    FrameTimer timer{*gpu};

    std::size_t good = 0; // good frames submitted
    const auto submit_good = [&timer, &buffer, &good] {
        const std::uint32_t value = frame_value(good);
        timer.submit(
            [&buffer, value](VkCommandBuffer commands) { fill_word(commands, *buffer, 1, value); });
        ++good;
    };
    int failing_calls = 0;
    const FrameTimer::RecordFunction failing = [&buffer, &failing_calls](VkCommandBuffer commands) {
        ++failing_calls;
        // Commands recorded before the throw, which must never run.
        fill_word(commands, *buffer, 0, thrown_value);
        throw RecordFailure("deliberate record failure");
    };

    std::size_t before = 0; // good frames in flight when record throws
    SECTION("with no frame in flight") {
        before = 0;
    }
    SECTION("with one frame in flight") {
        before = 1;
    }
    SECTION("with frames_in_flight frames in flight") {
        before = frames_in_flight;
    }
    for (std::size_t i = 0; i < before; ++i) {
        submit_good();
    }
    REQUIRE(timer.submitted() == before);

    // Twice in a row, so that the second throw finds the state the first left.
    for (int attempt = 1; attempt <= 2; ++attempt) {
        CAPTURE(attempt);
        CHECK_THROWS_MATCHES(timer.submit(failing), RecordFailure,
                             Message("deliberate record failure"));
        CHECK(failing_calls == attempt);
        CHECK(timer.submitted() == before); // not counted
        CHECK(timer.gpu_times_s().size() <= timer.submitted());
    }

    // Enough good frames to use every slot again, the one the failing frames had too, then wait.
    for (std::size_t i = 0; i < frames_in_flight + 1; ++i) {
        submit_good();
    }
    CHECK(timer.submitted() == good);
    timer.wait();

    CHECK(timer.submitted() == good);
    CHECK(timer.gpu_times_s().size() == good);
    check_times(timer.gpu_times_s());
    const std::vector<std::uint32_t> values = buffer->read();
    CHECK(values[0] == sentinel);              // nothing the failing frames recorded ran
    CHECK(values[1] == frame_value(good - 1)); // the good frames did, the last one last
}

// ---- Header: wait() -----------------------------------------------------------------------------

TEST_CASE("frame timer: wait() with nothing in flight does nothing, and wait() twice is fine",
          "[gpu]") {
    const std::unique_ptr<Device> gpu = make_device();
    require_timestamps(*gpu);
    const std::unique_ptr<Buffer> buffer = word_buffer(*gpu, 1);
    FrameTimer timer{*gpu};

    SECTION("on a new timer, once and twice") {
        timer.wait();
        CHECK(timer.submitted() == 0);
        CHECK(timer.gpu_times_s().empty());
        timer.wait();
        CHECK(timer.submitted() == 0);
        CHECK(timer.gpu_times_s().empty());
    }

    SECTION("twice after frames, and frames after a wait() add to the times already read") {
        std::size_t frames = 0;
        const auto submit = [&timer, &buffer, &frames] {
            const std::uint32_t value = frame_value(frames);
            timer.submit([&buffer, value](VkCommandBuffer commands) {
                fill_word(commands, *buffer, 0, value);
            });
            ++frames;
        };

        for (std::size_t i = 0; i < frames_in_flight + 1; ++i) {
            submit();
        }
        timer.wait();
        const std::vector<double> first = timer.gpu_times_s();
        CHECK(first.size() == frames);

        timer.wait(); // nothing in flight: the times are read once, not again
        CHECK(timer.submitted() == frames);
        CHECK(timer.gpu_times_s() == first);

        for (std::size_t i = 0; i < frames_in_flight + 2; ++i) {
            submit();
        }
        timer.wait();
        CHECK(timer.submitted() == frames);
        const std::vector<double>& times = timer.gpu_times_s();
        CHECK(times.size() == frames);
        check_times(times);
        CHECK(first_times(times, first.size()) == first);
        CHECK(buffer->read()[0] == frame_value(frames - 1));
    }
}

// ---- Header: the destructor waits for the frames in flight -------------------------------------

TEST_CASE("frame timer: destroying the timer with frames in flight, without wait(), waits for "
          "them and is validation-clean",
          "[gpu]") {
    const std::unique_ptr<Device> gpu = make_device();
    require_timestamps(*gpu);
    // Both outlive the timer, so that a destructor which did not wait would also be seen
    // destroying a buffer in use, besides its own command buffers, fences and queries.
    const std::unique_ptr<Buffer> heavy = heavy_buffer(*gpu);
    const std::unique_ptr<Buffer> buffer = word_buffer(*gpu, 1);

    std::size_t frames = 0;
    SECTION("nothing submitted") {
        frames = 0;
    }
    SECTION("one frame in flight") {
        frames = 1;
    }
    SECTION("frames_in_flight frames in flight") {
        frames = frames_in_flight;
    }
    SECTION("more frames submitted than frames_in_flight") {
        frames = frames_in_flight + 1;
    }

    {
        FrameTimer timer{*gpu};
        for (std::size_t i = 0; i < frames; ++i) {
            const std::uint32_t value = frame_value(i);
            // Heavy work first, so that the frames are still running when the timer goes.
            timer.submit([&heavy, &buffer, value](VkCommandBuffer commands) {
                heavy_work(commands, *heavy);
                fill_word(commands, *buffer, 0, value);
            });
        }
        CHECK(timer.submitted() == frames);
    } // destroyed here, without wait()

    // The destructor waited for the frames: the last one's write is there, with no other wait.
    const std::uint32_t expected = frames == 0 ? sentinel : frame_value(frames - 1);
    CHECK(buffer->read()[0] == expected);
    CHECK(gpu->wait_idle() == VK_SUCCESS);

    // Nothing was left behind on the device: another timer on it submits and times a frame.
    const std::uint32_t next_value = frame_value(frames); // no earlier frame wrote it
    FrameTimer again{*gpu};
    again.submit([&buffer, next_value](VkCommandBuffer commands) {
        fill_word(commands, *buffer, 0, next_value);
    });
    again.wait();
    CHECK(again.submitted() == 1);
    CHECK(again.gpu_times_s().size() == 1);
    check_times(again.gpu_times_s());
    CHECK(buffer->read()[0] == next_value);
}

// ---- Review: destroyed straight after record throws --------------------------------------------

TEST_CASE("frame timer: a timer destroyed straight after record throws, its command buffer still "
          "recording, is validation-clean",
          "[gpu]") {
    const std::unique_ptr<Device> gpu = make_device();
    const auto failing = [](VkCommandBuffer) { throw RecordFailure("deliberate record failure"); };
    SECTION("with no frame in flight") {
        FrameTimer timer(*gpu);
        CHECK_THROWS_AS(timer.submit(failing), RecordFailure);
    }
    SECTION("with a frame in flight") {
        FrameTimer timer(*gpu);
        timer.submit([](VkCommandBuffer) {});
        CHECK_THROWS_AS(timer.submit(failing), RecordFailure);
        CHECK(timer.submitted() == 1);
    }
    CHECK(gpu->wait_idle() == VK_SUCCESS);
}
