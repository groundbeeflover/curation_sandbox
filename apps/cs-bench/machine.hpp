// SPDX-License-Identifier: Apache-2.0

#pragma once

// What cs-bench says about the machine it runs on: the slugs that name baselines and choose
// budgets (bench/baselines/<machine>/, the hardware of bench/budgets.json), the CPU's name, the
// process's peak resident memory, and the percentiles of a run's times.

#include <cstdint>
#include <span>
#include <string>
#include <string_view>

namespace cs_bench {

// A slug as scripts/perf-compare.py reads one: 1 to 64 characters of a-z, 0-9, '.' and '-',
// starting with a letter or digit.
bool is_slug(std::string_view text);

// The GPU's slug, from its Vulkan device name and driver name (gpu::DeviceReport): the model
// without its maker, its brand words or anything in brackets, lower case, with each run of other
// characters than a-z and 0-9 made one '-'. "AMD Radeon 780M Graphics (RADV PHOENIX)" is
// radeon-780m, "NVIDIA GeForce RTX 2060" rtx-2060, "Intel(R) Iris(R) Xe Graphics (TGL GT2)"
// iris-xe; Mesa's llvmpipe driver is lavapipe whatever its name says. At most 64 characters;
// "unknown-gpu" if nothing is left.
std::string gpu_slug(std::string_view device_name, std::string_view driver_name);

// The CPU's slug, from its brand string: the model without its maker, its brand words, what
// follows " w/ ", " with " or "@" (the integrated GPU, the clock), anything in brackets, the
// core count and the generation, in the form of gpu_slug. "PRO" is dropped too: a Ryzen 7 PRO
// 8840U is the Ryzen 7 8840U of the budgets, with management features. "AMD Ryzen 7 PRO 8840U w/
// Radeon 780M Graphics" is ryzen-7-8840u, "Intel(R) Core(TM) i7-1165G7 @ 2.80GHz" core-i7-1165g7.
// "unknown-cpu" if nothing is left.
std::string cpu_slug(std::string_view brand);

// The CPU's brand string from CPUID (x86 only), without its padding; empty when unknown.
std::string cpu_brand();

// The process's peak resident memory in bytes so far (Linux and macOS: getrusage; Windows: the
// peak working set); 0 when unknown.
std::uint64_t peak_resident_bytes();

// The 50th, 95th and 99th percentiles of the values, by the nearest rank: the p-th is the smallest
// value with at least p of the values at or below it. All 0 for no values.
struct Percentiles {
    double p50 = 0.0;
    double p95 = 0.0;
    double p99 = 0.0;
};
Percentiles percentiles(std::span<const double> values);

} // namespace cs_bench
