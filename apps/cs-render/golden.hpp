// SPDX-License-Identifier: Apache-2.0

#pragma once

// cs-render golden: one golden-image test (tests/golden/README.md).
//
//   cs-render golden <test-folder> [--update] [--out <folder>] [--threads <n>]
//
// renders the scene <test-folder>/test.json describes, at its tier, size, samples and seed, and
// compares it with <test-folder>/ref.<driver>.exr, the reference for the driver that rendered it:
// cpu for the path tier, which the engine renders, and for the Standard tier the Vulkan device's
// driver (driver_label in standard.hpp: lavapipe, radv). It passes when the mean FLIP and the
// mean absolute error are both within test.json's tolerances. On a failure it writes the render, a
// difference image and a FLIP heat map to <folder>, by default build/<preset>/golden-out/<name>/,
// and on a failure or a skip for want of a reference the candidate ref.<driver>.exr too. --update
// writes the render as the new reference instead; without it, nothing in the test folder is ever
// written. A validation message from the Standard tier's device fails the test, as it fails any
// GPU test. Without a device, or without a reference for the driver, the test skips, unless
// CS_REQUIRE_GPU=1 is set (as in CI), when it fails.

namespace cs_render {

// The exit code of a test with no reference for the running driver, which CTest shows as skipped
// rather than passed (SKIP_RETURN_CODE in cmake/CsGolden.cmake). 77 is what Automake's test
// harness and Meson use for a skip.
inline constexpr int exit_skip = 77;

// Runs `cs-render golden ...`, where argv[0] is "golden", and returns the exit code: 0 within the
// tolerances (or the reference updated), 1 outside them or on an error, 2 for a usage error,
// exit_skip without a reference (1 under CS_REQUIRE_GPU=1).
int golden_main(int argc, char* argv[]);

} // namespace cs_render
