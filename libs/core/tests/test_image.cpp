// SPDX-License-Identifier: Apache-2.0

#include <cs/core/image.hpp>

#include <catch2/catch_test_macros.hpp>

#include <cstddef>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <limits>
#include <stdexcept>
#include <string>
#include <system_error>
#include <vector>

TEST_CASE("a new image is black and has the requested size", "[core][image]") {
    const cs::Image image(4, 3);
    CHECK(image.width() == 4);
    CHECK(image.height() == 3);
    CHECK(image.at(3, 2).r == 0.0f);
    CHECK(image.at(3, 2).g == 0.0f);
    CHECK(image.at(3, 2).b == 0.0f);
}

TEST_CASE("an image refuses sizes that are not positive", "[core][image]") {
    CHECK_THROWS_AS(cs::Image(0, 10), std::invalid_argument);
    CHECK_THROWS_AS(cs::Image(10, -1), std::invalid_argument);
}

TEST_CASE("linear values become 8-bit sRGB values", "[core][image][accuracy]") {
    // Exact: each expected value is the sRGB curve of IEC 61966-2-1 rounded to the nearest of 256
    // steps, far from a rounding boundary.
    CHECK(cs::linear_to_srgb8(0.0f) == 0);
    CHECK(cs::linear_to_srgb8(1.0f) == 255);

    // sRGB is not linear: half the light is stored as 188, not 128.
    CHECK(cs::linear_to_srgb8(0.5f) == 188);

    // Values outside [0, 1], and NaN, are clamped.
    CHECK(cs::linear_to_srgb8(4.0f) == 255);
    CHECK(cs::linear_to_srgb8(-1.0f) == 0);
    CHECK(cs::linear_to_srgb8(std::numeric_limits<float>::quiet_NaN()) == 0);
}

namespace {

// A file of this test's own under the working directory, which CTest sets to the module's build
// folder, so two presets or two worktrees testing at once never share it (the system's temporary
// folder is shared by all of them). Removed first, in case an earlier run crashed.
std::filesystem::path temp_file(const std::string& name) {
    const std::filesystem::path folder = std::filesystem::current_path() / "core_test_scratch";
    std::filesystem::create_directories(folder);
    const std::filesystem::path path = folder / ("test_image_" + name);
    std::error_code ignored;
    std::filesystem::remove(path, ignored);
    return path;
}

} // namespace

TEST_CASE("write_ppm writes a P6 header and every pixel as 8-bit sRGB, row by row",
          "[core][image]") {
    // A 3 x 2 image of distinct values, so a pixel out of place or a channel swapped shows.
    cs::Image image(3, 2);
    const float values[] = {0.0f, 0.01f, 0.02f, 0.05f, 0.1f, 0.2f, 0.3f,  0.4f,   0.5f,
                            0.6f, 0.7f,  0.8f,  0.9f,  1.0f, 2.0f, -1.0f, 0.001f, 0.25f};
    std::size_t i = 0;
    for (int y = 0; y < 2; ++y) {
        for (int x = 0; x < 3; ++x) {
            image.at(x, y) = {values[i], values[i + 1], values[i + 2]};
            i += 3;
        }
    }

    const std::filesystem::path path = temp_file("round_trip.ppm");
    image.write_ppm(path);
    std::ifstream in(path, std::ios::binary);
    REQUIRE(in);
    const std::vector<unsigned char> bytes{std::istreambuf_iterator<char>(in),
                                           std::istreambuf_iterator<char>()};
    in.close();
    std::filesystem::remove(path);

    const std::string header = "P6\n3 2\n255\n";
    REQUIRE(bytes.size() == header.size() + 3 * 2 * 3);
    CHECK(std::string(bytes.begin(), bytes.begin() + static_cast<std::ptrdiff_t>(header.size())) ==
          header);
    for (std::size_t k = 0; k < std::size(values); ++k) {
        CAPTURE(k, values[k]);
        CHECK(bytes[header.size() + k] == cs::linear_to_srgb8(values[k]));
    }
}

TEST_CASE("write_ppm throws std::runtime_error when the file cannot be opened", "[core][image]") {
    const cs::Image image(2, 2);
    CHECK_THROWS_AS(image.write_ppm(std::filesystem::temp_directory_path() /
                                    "cs_core_test_image_missing_folder" / "image.ppm"),
                    std::runtime_error);
}

#ifdef __linux__
TEST_CASE("write_ppm reports a disk that fills at the last flush", "[core][image]") {
    // /dev/full opens and buffers a write, then fails when the stream flushes it: only closing
    // the stream and checking it again shows the error.
    REQUIRE(std::filesystem::exists("/dev/full"));
    const cs::Image image(2, 2);
    CHECK_THROWS_AS(image.write_ppm("/dev/full"), std::runtime_error);
}
#endif
