// SPDX-License-Identifier: Apache-2.0

// The slugs that name baselines and choose budgets, and the percentiles of a run (machine.hpp,
// M1-28, issue #83). Device names are as Vulkan drivers report them; CPU brands as CPUID does.

#include "bench.hpp"
#include "machine.hpp"

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <cmath>
#include <numbers>
#include <string>
#include <vector>

using Catch::Matchers::WithinAbs;
using cs_bench::cpu_slug;
using cs_bench::gpu_slug;
using cs_bench::is_slug;
using cs_bench::percentiles;

// ---- The machine slug names bench/baselines/<machine>/ and matches the budgets' hardware --------

TEST_CASE("slugs: the GPU's slug is the model, as the budgets name it", "[bench]") {
    // The reference hardware of bench/budgets.json, as RADV, NVIDIA's driver and Mesa's ANV
    // name it, and AMD's Windows driver.
    CHECK(gpu_slug("AMD Radeon 780M Graphics (RADV PHOENIX)", "radv") == "radeon-780m");
    CHECK(gpu_slug("AMD Radeon(TM) 780M Graphics", "AMD proprietary driver") == "radeon-780m");
    CHECK(gpu_slug("NVIDIA GeForce RTX 2060", "NVIDIA") == "rtx-2060");
    CHECK(gpu_slug("Intel(R) Iris(R) Xe Graphics (TGL GT2)", "Intel open-source Mesa driver") ==
          "iris-xe");
    // Others keep what tells them apart.
    CHECK(gpu_slug("NVIDIA GeForce RTX 4070 Laptop GPU", "NVIDIA") == "rtx-4070-laptop");
    CHECK(gpu_slug("AMD Radeon RX 6600 (RADV NAVI23)", "radv") == "radeon-rx-6600");
    CHECK(gpu_slug("Intel(R) Arc(TM) A770 Graphics (DG2)", "Intel open-source Mesa driver") ==
          "arc-a770");
}

TEST_CASE("slugs: lavapipe is lavapipe, whatever its device name says", "[bench]") {
    CHECK(gpu_slug("llvmpipe (LLVM 19.1.7, 256 bits)", "llvmpipe") == "lavapipe");
    CHECK(gpu_slug("llvmpipe (LLVM 23.1.5, 256 bits)", "llvmpipe") == "lavapipe");
}

TEST_CASE("slugs: a GPU's slug is a slug even from a hostile name", "[bench]") {
    CHECK(gpu_slug("", "") == "unknown-gpu");
    CHECK(gpu_slug("NVIDIA GeForce", "") == "unknown-gpu");
    CHECK(gpu_slug("(((", "") == "unknown-gpu");
    CHECK(gpu_slug("  Ünïcode ✓ GPU 9000 ", "") == "n-code-9000");
    CHECK(gpu_slug("A..B--C", "") == "a-b-c");
    const std::string long_name(300, 'x');
    const std::string slug = gpu_slug(long_name, "");
    CHECK(slug.size() == 64);
    CHECK(is_slug(slug));
    const std::string long_words = "word " + std::string(70, 'y');
    CHECK(gpu_slug(long_words, "").size() <= 64);
    CHECK(is_slug(gpu_slug(long_words, "")));
}

// ---- The CPU slug matches the budgets' reference CPU
// ---------------------------------------------

TEST_CASE("slugs: the CPU's slug is the model, as the budgets name it", "[bench]") {
    // The owner's reference CPU is the PRO variant of the budgets' Ryzen 7 8840U.
    CHECK(cpu_slug("AMD Ryzen 7 PRO 8840U w/ Radeon 780M Graphics") == "ryzen-7-8840u");
    CHECK(cpu_slug("AMD Ryzen 7 8840U w/ Radeon 780M Graphics") == "ryzen-7-8840u");
    CHECK(cpu_slug("AMD Ryzen 7 8840U with Radeon 780M Graphics    ") == "ryzen-7-8840u");
    CHECK(cpu_slug("AMD Ryzen 9 7950X 16-Core Processor") == "ryzen-9-7950x");
    // CPUID pads Intel's brand strings with leading spaces.
    CHECK(cpu_slug("       Intel(R) Core(TM) i7-1165G7 @ 2.80GHz") == "core-i7-1165g7");
    CHECK(cpu_slug("12th Gen Intel(R) Core(TM) i7-1260P") == "core-i7-1260p");
    CHECK(cpu_slug("Intel(R) Core(TM) Ultra 7 155H") == "core-ultra-7-155h");
}

TEST_CASE("slugs: a CPU's slug is a slug even from a hostile brand", "[bench]") {
    CHECK(cpu_slug("") == "unknown-cpu");
    CHECK(cpu_slug("AMD PRO Processor") == "unknown-cpu");
    CHECK(cpu_slug("@@@") == "unknown-cpu");
    CHECK(is_slug(cpu_slug(std::string(500, 'z'))));
}

TEST_CASE("slugs: the CPU's brand, where CPUID gives one, has a slug", "[bench]") {
    const std::string brand = cs_bench::cpu_brand();
    INFO("brand: " << brand);
    CHECK(brand.size() <= 48);
    CHECK(is_slug(cpu_slug(brand)));
    if (!brand.empty()) {
        CHECK(brand.front() != ' ');
        CHECK(brand.back() != ' ');
    }
}

TEST_CASE("slugs: is_slug is perf-compare.py's slug", "[bench]") {
    CHECK(is_slug("empty-room"));
    CHECK(is_slug("gallery-50"));
    CHECK(is_slug("a"));
    CHECK(is_slug("6656a51-dirty"));
    CHECK(is_slug("v1.2"));
    CHECK(is_slug(std::string(64, 'a')));
    CHECK_FALSE(is_slug(""));
    CHECK_FALSE(is_slug(std::string(65, 'a')));
    CHECK_FALSE(is_slug("-room"));
    CHECK_FALSE(is_slug(".room"));
    CHECK_FALSE(is_slug("Empty-Room"));
    CHECK_FALSE(is_slug("empty room"));
    CHECK_FALSE(is_slug("empty_room"));
    CHECK_FALSE(is_slug("empty/room"));
}

// ---- Percentiles by the nearest rank ---------------------------------------------------------

TEST_CASE("percentiles: the 50th, 95th and 99th are by the nearest rank", "[bench]") {
    std::vector<double> values;
    for (int i = 100; i >= 1; --i) {
        values.push_back(i * 1e-3); // 1 to 100 ms, in reverse: the order given does not matter
    }
    const cs_bench::Percentiles hundred = percentiles(values);
    CHECK(hundred.p50 == 50e-3);
    CHECK(hundred.p95 == 95e-3);
    CHECK(hundred.p99 == 99e-3);

    // Ten frames: p95 and p99 are both the slowest, p50 the fifth.
    const cs_bench::Percentiles ten =
        percentiles(std::vector<double>{5, 1, 9, 3, 7, 2, 8, 4, 10, 6});
    CHECK(ten.p50 == 5);
    CHECK(ten.p95 == 10);
    CHECK(ten.p99 == 10);

    const cs_bench::Percentiles none = percentiles(std::vector<double>{});
    CHECK((none.p50 == 0 && none.p95 == 0 && none.p99 == 0));
    const cs_bench::Percentiles one = percentiles(std::vector<double>{4.0});
    CHECK((one.p50 == 4.0 && one.p95 == 4.0 && one.p99 == 4.0));
}

// ---- The scripted path ---------------------------------------------------------------------

TEST_CASE("camera path: the camera sways and turns, and comes back", "[bench]") {
    cs::world::Camera start;
    start.position_m = {3.0, 3.0, 1.6};
    start.forward = {0.0, -1.0, 0.0};
    start.up = {0.0, 0.0, 1.0};
    start.vertical_fov_rad = 50.0 * std::numbers::pi / 180.0;

    const cs::world::Camera first = cs_bench::camera_on_path(start, 0, 600);
    CHECK(first == start);

    // A quarter of the way: swayed fully to the side (forward x up is -x here), turned fully.
    const cs::world::Camera quarter = cs_bench::camera_on_path(start, 150, 600);
    CHECK_THAT(quarter.position_m.x, WithinAbs(3.0 - cs_bench::sway_m, 1e-12));
    CHECK_THAT(quarter.position_m.y, WithinAbs(3.0, 1e-12));
    CHECK_THAT(quarter.position_m.z, WithinAbs(1.6, 1e-12));
    CHECK_THAT(std::acos(-quarter.forward.y), WithinAbs(cs_bench::turn_rad, 1e-9));
    CHECK_THAT(quarter.forward.z, WithinAbs(0.0, 1e-12));
    CHECK_THAT(quarter.up.z, WithinAbs(1.0, 1e-12));

    // Every camera keeps unit, perpendicular forward and up, and the same lens.
    for (std::uint32_t i = 0; i < 600; i += 37) {
        const cs::world::Camera c = cs_bench::camera_on_path(start, i, 600);
        CHECK_THAT(std::hypot(c.forward.x, c.forward.y, c.forward.z), WithinAbs(1.0, 1e-12));
        CHECK_THAT(c.forward.x * c.up.x + c.forward.y * c.up.y + c.forward.z * c.up.z,
                   WithinAbs(0.0, 1e-12));
        CHECK(c.vertical_fov_rad == start.vertical_fov_rad);
    }
}
