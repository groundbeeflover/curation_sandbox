// SPDX-License-Identifier: Apache-2.0

#pragma once

// One benchmark run: a scene folder opened and drawn along a scripted camera path, offscreen,
// each frame the Standard tier's pass and the tone-mapping pass, with what it cost.

#include <cs/gpu/device.hpp>
#include <cs/world/world.hpp>

#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace cs_bench {

struct RunSettings {
    std::filesystem::path scene; // a project folder: bench/scenes/<scene>
    std::uint32_t width = 1920;  // pixels
    std::uint32_t height = 1080; // pixels
    std::uint32_t frames = 600;  // timed frames, after the first and the warm-up
};

// The EV100 frames are tone mapped at when the viewpoint has none: the pass costs the same at any
// exposure, and metering would need the image read back.
inline constexpr double fallback_ev100 = 8.0;

// Frames drawn after the first and before the timed ones, untimed: the first few frames after a
// scene opens run slower (caches, the GPU's clock rising), which the load time already counts,
// and the budgets are for walking through a scene, not opening it.
inline constexpr std::uint32_t warm_up_frames = 30;

// The scripted path: the first viewpoint sways sideways by up to sway_m and turns about the
// vertical by up to turn_rad, once each way over the run, so that every frame differs and the
// view stays inside a room seen from its viewpoint.
inline constexpr double sway_m = 0.25;
inline constexpr double turn_rad = 0.2617993877991494; // 15 degrees

// The camera of frame i of n: phase 2 pi i / n of the sway and the turn. The world's up is z.
cs::world::Camera camera_on_path(const cs::world::Camera& start, std::uint32_t i, std::uint32_t n);

// What a run measured, in SI units.
struct Measurement {
    std::vector<double> frame_times_s;  // one per timed frame: the CPU's wall clock, start to start
    std::vector<double> gpu_times_s;    // one per timed frame, from timestamps
    double load_time_s = 0.0;           // opening the scene to the end of its first frame
    std::uint64_t gpu_memory_bytes = 0; // the most VMA held on the device, staging included
    std::uint64_t process_memory_bytes = 0; // peak resident, less gpu_memory_bytes on a cpu device
};

// Opens the scene, draws its first frame (the load time ends when the GPU has finished it) and
// warm_up_frames more from the start of the path, then times settings.frames frames along the
// path with up to gpu::FrameTimer::frames_in_flight in flight.
// A frame's time runs from the start of its recording to the start of the next frame's, the
// last's to the return of its submit(): with frames in flight, the time the frame took the CPU,
// waiting for a frame slot included. The device should be made for the run: its peak memory
// since it was made is the run's. The scene's problems (a part the world or the GPU
// cannot show) are warnings on stderr. Throws std::runtime_error for a scene with no viewpoint,
// and as the document, the world and the gpu module do.
Measurement run(const cs::gpu::Device& device, const RunSettings& settings);

} // namespace cs_bench
