// SPDX-License-Identifier: Apache-2.0

#include "bench.hpp"

#include "machine.hpp"

#include <cs/doc/project_io.hpp>
#include <cs/gpu/frame_timer.hpp>
#include <cs/gpu/scene.hpp>
#include <cs/gpu/standard_tier.hpp>
#include <cs/gpu/tonemap.hpp>
#include <cs/world/compile.hpp>

#include <glm/geometric.hpp>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <iostream>
#include <numbers>
#include <stdexcept>

namespace cs_bench {
namespace {

using Clock = std::chrono::steady_clock;

double seconds(Clock::duration duration) {
    return std::chrono::duration<double>(duration).count();
}

// v turned about the z axis by the angle whose cosine is c and sine s.
glm::dvec3 turned(const glm::dvec3& v, double c, double s) {
    return {c * v.x - s * v.y, s * v.x + c * v.y, v.z};
}

} // namespace

cs::world::Camera camera_on_path(const cs::world::Camera& start, std::uint32_t i, std::uint32_t n) {
    const double phase =
        n == 0 ? 0.0 : 2.0 * std::numbers::pi * static_cast<double>(i) / static_cast<double>(n);
    const double wave = std::sin(phase);
    const double c = std::cos(turn_rad * wave);
    const double s = std::sin(turn_rad * wave);
    cs::world::Camera camera = start;
    const glm::dvec3 side = glm::cross(start.forward, start.up); // unit: they are perpendicular
    camera.position_m = start.position_m + side * (sway_m * wave);
    camera.forward = turned(start.forward, c, s);
    camera.up = turned(start.up, c, s);
    return camera;
}

Measurement run(const cs::gpu::Device& device, const RunSettings& settings) {
    Measurement measured;
    const Clock::time_point open = Clock::now();

    const cs::doc::Document document = cs::doc::load_project_folder(settings.scene);
    const cs::world::World world = cs::world::compile(document);
    for (const cs::world::Problem& problem : world.problems) {
        std::cerr << "cs-bench: warning: " << problem.entity.to_string() << ": " << problem.reason
                  << '\n';
    }
    if (world.cameras.empty()) {
        throw std::runtime_error("the scene has no viewpoint to walk from");
    }
    const cs::gpu::Scene scene(device, world,
                               cs::gpu::project_texture_loader(settings.scene / "assets"));
    for (const cs::gpu::TextureProblem& problem : scene.problems()) {
        std::cerr << "cs-bench: warning: image " << problem.asset.sha256 << "."
                  << problem.asset.extension
                  << " is shown as its base colour on the GPU: " << problem.reason << '\n';
    }
    const cs::gpu::StandardTier tier(device, scene, world.lights, settings.width, settings.height);
    const cs::gpu::ToneMapPass tone_map(device, tier);
    cs::gpu::FrameTimer timer(device);

    const cs::world::Camera& start = world.cameras.front();
    const double ev100 = start.ev100.value_or(fallback_ev100);
    // Each frame as the app draws it: the Standard tier's pass, then the tone map into the
    // display image. The function is made once, so that a frame allocates nothing; the camera
    // goes to the GPU as push constants, so frames in flight do not share it.
    cs::world::Camera camera = start;
    const cs::gpu::FrameTimer::RecordFunction record = [&](auto commands) {
        tier.record(commands, camera);
        tone_map.record(commands, ev100);
    };
    const auto draw = [&](const cs::world::Camera& next) {
        camera = next;
        timer.submit(record);
    };

    draw(start); // the path's first camera
    timer.wait();
    measured.load_time_s = seconds(Clock::now() - open);

    // No wait() after the warm-up: its frames are still in flight when the timed ones start, so
    // that the first timed frames wait for a frame slot as every later one does.
    for (std::uint32_t i = 0; i < warm_up_frames; ++i) {
        draw(start);
    }
    const std::size_t untimed = timer.submitted();

    // Each frame's start, then when the last one's submit() returned, where the next would start:
    // each frame's time is the time its submit() took, waiting for a frame slot included.
    std::vector<Clock::time_point> starts;
    starts.reserve(std::size_t{settings.frames} + 1);
    for (std::uint32_t i = 0; i < settings.frames; ++i) {
        starts.push_back(Clock::now());
        draw(camera_on_path(start, i, settings.frames));
    }
    starts.push_back(Clock::now());
    timer.wait();

    measured.frame_times_s.reserve(settings.frames);
    for (std::size_t i = 0; i + 1 < starts.size(); ++i) {
        measured.frame_times_s.push_back(seconds(starts[i + 1] - starts[i]));
    }
    // The first frame's GPU time is the load's; the warm-up's are left out too.
    const std::vector<double>& gpu_times = timer.gpu_times_s();
    measured.gpu_times_s.assign(gpu_times.begin() + static_cast<std::ptrdiff_t>(untimed),
                                gpu_times.end());
    // The device was made for this run, so its peak is the run's: the scene's staging included.
    measured.gpu_memory_bytes = cs::gpu::memory_in_use(device).peak_block_bytes;
    // On a cpu device (lavapipe) the device memory is the process's own: left out of the
    // process's, so that the two budgets do not count it twice (perf-compare.py --help).
    const std::uint64_t resident = peak_resident_bytes();
    measured.process_memory_bytes = device.report().type == cs::gpu::DeviceType::cpu
                                        ? resident - std::min(resident, measured.gpu_memory_bytes)
                                        : resident;
    return measured;
}

} // namespace cs_bench
