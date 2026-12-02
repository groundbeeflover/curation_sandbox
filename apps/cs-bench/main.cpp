// SPDX-License-Identifier: Apache-2.0

// cs-bench: measures the performance budgets of the blueprint (section 6) on a benchmark scene.
//
//   cs-bench <scene-folder> --tier standard --size 1920x1080 --frames 600 --out <result>.json
//
// opens the scene (a project folder, bench/scenes/<scene>), draws its first frame and a short
// untimed warm-up, then walks a scripted camera path offscreen (bench.hpp), each frame the
// Standard tier's pass and the tone-mapping pass, and writes the result that
// scripts/perf-compare.py reads (its --help is the schema): frame time and GPU time percentiles,
// GPU and process memory, load time, the device and the source revision. Times mean something
// only in a release build, with validation off.
//
//   cs-bench --device-report
//
// prints the Vulkan device, then the machine's and the CPU's slugs, which name the baselines
// (bench/baselines/<machine>/<scene>-<tier>.json) and choose the budgets that apply.

#include "bench.hpp"
#include "machine.hpp"
#include "revision.hpp"

#include <cs/core/image_io.hpp>
#include <cs/gpu/device.hpp>

#include <nlohmann/json.hpp>

#include <atomic>
#include <charconv>
#include <cstdint>
#include <cstdlib>
#include <exception>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <optional>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>

namespace {

namespace fs = std::filesystem;
using nlohmann::ordered_json;

constexpr int exit_failure = 1;
constexpr int exit_usage = 2;
constexpr std::uint32_t max_frames = 100'000;

constexpr std::string_view usage =
    "usage: cs-bench <scene-folder> --out <result>.json [--tier standard] [--size 1920x1080]\n"
    "                [--frames 600]\n"
    "       cs-bench --device-report\n"
    "\n"
    "Opens the scene, draws its first frame and a short warm-up, then --frames frames along a\n"
    "scripted camera path, offscreen, and writes the result scripts/perf-compare.py reads:\n"
    "frame and GPU time percentiles, GPU and process memory, the load time, the device and the\n"
    "source revision.\n"
    "The scene's name is its folder's, a lower-case slug such as empty-room. Only the Standard\n"
    "tier exists yet. --device-report prints the Vulkan device and the machine's and CPU's\n"
    "slugs, which name baselines (CS_GPU_DEVICE chooses a device). Measure in a release build.\n";

struct UsageError : std::runtime_error {
    using std::runtime_error::runtime_error;
};

std::uint32_t parse_number(std::string_view flag, std::string_view text, std::uint32_t high) {
    std::uint32_t value = 0;
    const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), value);
    if (error != std::errc() || end != text.data() + text.size() || value < 1 || value > high) {
        throw UsageError(std::string(flag) + " takes a whole number from 1 to " +
                         std::to_string(high) + ", not \"" + std::string(text) + "\"");
    }
    return value;
}

struct Arguments {
    cs_bench::RunSettings run;
    std::string scene_name; // the folder's name
    fs::path out;
};

// The scene folder's name: its last component, ignoring a trailing separator, "." and "..".
std::string folder_name(const fs::path& folder) {
    fs::path normal = fs::absolute(folder).lexically_normal();
    if (normal.filename().empty()) {
        normal = normal.parent_path();
    }
    return normal.filename().string();
}

Arguments parse_arguments(int argc, char* argv[]) {
    Arguments arguments;
    bool have_scene = false;
    for (int i = 1; i < argc; ++i) {
        const std::string_view arg = argv[i];
        if (arg == "--help" || arg == "-h") {
            std::cout << usage;
            std::exit(0);
        }
        if (arg == "--device-report") {
            throw UsageError("--device-report takes nothing else: cs-bench --device-report");
        }
        // A single dash is a mistyped option, never a scene folder, whose name is a slug.
        if (arg.starts_with('-') && !arg.starts_with("--")) {
            throw UsageError("unknown option " + std::string(arg));
        }
        if (!arg.starts_with("--")) {
            if (arg.empty()) {
                throw UsageError("an empty scene folder");
            }
            if (have_scene) {
                throw UsageError("more than one scene folder: \"" + std::string(arg) + "\"");
            }
            arguments.run.scene = fs::path(arg);
            have_scene = true;
            continue;
        }
        if (i + 1 >= argc) {
            throw UsageError(std::string(arg) + " needs a value");
        }
        const std::string_view value = argv[++i];
        if (arg == "--tier") {
            if (value == "raytraced") {
                throw UsageError("the Ray-traced tier arrives in milestone 5; --tier is standard");
            }
            if (value != "standard") {
                throw UsageError("--tier is standard, not \"" + std::string(value) + "\"");
            }
        } else if (arg == "--size") {
            const std::size_t x = value.find('x');
            if (x == std::string_view::npos) {
                throw UsageError("--size is <width>x<height>, such as 1920x1080");
            }
            constexpr auto side = static_cast<std::uint32_t>(cs::max_image_side);
            arguments.run.width = parse_number("--size", value.substr(0, x), side);
            arguments.run.height = parse_number("--size", value.substr(x + 1), side);
            if (std::int64_t{arguments.run.width} * arguments.run.height > cs::max_image_pixels) {
                throw UsageError("--size is larger than " + std::to_string(cs::max_image_pixels) +
                                 " pixels");
            }
        } else if (arg == "--frames") {
            arguments.run.frames = parse_number("--frames", value, max_frames);
        } else if (arg == "--out") {
            arguments.out = fs::path(value);
        } else {
            throw UsageError("unknown option " + std::string(arg));
        }
    }
    if (!have_scene) {
        throw UsageError("no scene folder");
    }
    if (arguments.out.empty()) {
        throw UsageError("no --out <result>.json");
    }
    arguments.scene_name = folder_name(arguments.run.scene);
    if (!cs_bench::is_slug(arguments.scene_name)) {
        throw UsageError("the scene folder's name, \"" + arguments.scene_name.substr(0, 64) +
                         "\", must be a lower-case slug such as empty-room");
    }
    return arguments;
}

// Headless; the validation layer as in a GPU test (ADR 0011): required in a debug build under
// CS_REQUIRE_GPU=1, otherwise the gpu module's default (on in a debug build when installed, off in
// release, where times are measured). CS_GPU_DEVICE chooses among several devices.
cs::gpu::DeviceOptions device_options() {
    cs::gpu::DeviceOptions options;
#ifndef NDEBUG
    if (cs::gpu::gpu_required()) {
        options.validation = cs::gpu::Validation::required;
    }
#endif
    return options;
}

// Counts the validation layer's warnings and errors while it lives, printing each; any one fails
// the run, as it fails a GPU test. Messages of kind general (the loader) are printed but not
// counted. Make it before the Device and let it outlive it.
class ValidationCounter {
  public:
    ValidationCounter() {
        previous_ = cs::gpu::set_validation_handler([this](const cs::gpu::ValidationMessage& m) {
            std::cerr << cs::gpu::to_string(m) << '\n';
            if (m.severity >= cs::gpu::ValidationMessage::Severity::warning &&
                m.kind != cs::gpu::ValidationMessage::Kind::general) {
                count_.fetch_add(1);
            }
        });
    }
    ~ValidationCounter() { cs::gpu::set_validation_handler(std::move(previous_)); }
    ValidationCounter(const ValidationCounter&) = delete;
    ValidationCounter& operator=(const ValidationCounter&) = delete;
    ValidationCounter(ValidationCounter&&) = delete;
    ValidationCounter& operator=(ValidationCounter&&) = delete;

    // Call once the Device is gone, so that what its destruction reports counts too.
    void throw_if_reported() const {
        if (count_.load() > 0) {
            throw std::runtime_error("the validation layer reported " +
                                     std::to_string(count_.load()) + " warnings or errors (above)");
        }
    }

  private:
    std::atomic<std::size_t> count_{0};
    cs::gpu::ValidationHandler previous_;
};

std::string api_version(std::uint32_t version) {
    return std::to_string(VK_API_VERSION_MAJOR(version)) + "." +
           std::to_string(VK_API_VERSION_MINOR(version)) + "." +
           std::to_string(VK_API_VERSION_PATCH(version));
}

int print_device_report() {
    const ValidationCounter validation;
    {
        const cs::gpu::Device device(device_options());
        const cs::gpu::DeviceReport& report = device.report();
        const std::string brand = cs_bench::cpu_brand();
        std::cout << report.to_string()
                  << "\nmachine: " << cs_bench::gpu_slug(report.name, report.driver)
                  << "\ncpu: " << cs_bench::cpu_slug(brand) << " ("
                  << (brand.empty() ? "unknown" : brand) << ")\n";
    }
    validation.throw_if_reported();
    return 0;
}

std::string fixed(double value, int decimals, std::string_view unit) {
    std::ostringstream out;
    out << std::fixed << std::setprecision(decimals) << value << ' ' << unit;
    return out.str();
}

int run(const Arguments& arguments) {
    // Before the device, which takes a while and may be missing: a mistyped folder is the error
    // to report.
    if (!fs::is_directory(arguments.run.scene)) {
        throw std::runtime_error("no scene folder at " + arguments.run.scene.string());
    }
    const ValidationCounter validation;
    ordered_json result;
    cs_bench::Measurement m;
    {
        const cs::gpu::Device device(device_options());
        const cs::gpu::DeviceReport& report = device.report();
#ifndef NDEBUG
        std::cerr << "cs-bench: warning: a debug build: its times are not the budgets'\n";
#endif
        if (report.validation) {
            std::cerr << "cs-bench: warning: the validation layer is on: times are inflated\n";
        }
        m = cs_bench::run(device, arguments.run);

        result["schema"] = 1;
        result["scene"] = arguments.scene_name;
        result["tier"] = "standard";
        result["size"] = {arguments.run.width, arguments.run.height};
        result["frames"] = arguments.run.frames;
        result["machine"] = cs_bench::gpu_slug(report.name, report.driver);
        result["cpu"] = cs_bench::cpu_slug(cs_bench::cpu_brand());
        result["device"] = {{"name", report.name},
                            {"type", cs::gpu::to_string(report.type)},
                            {"driver", report.driver_info},
                            {"api_version", api_version(report.api_version)}};
        result["git_revision"] = cs_bench::git_revision;
    }
    validation.throw_if_reported();

    const cs_bench::Percentiles frame = cs_bench::percentiles(m.frame_times_s);
    const cs_bench::Percentiles gpu = cs_bench::percentiles(m.gpu_times_s);
    result["metrics"] = {{"frame_time_p50_s", frame.p50},
                         {"frame_time_p95_s", frame.p95},
                         {"frame_time_p99_s", frame.p99},
                         {"gpu_time_p50_s", gpu.p50},
                         {"gpu_time_p95_s", gpu.p95},
                         {"gpu_time_p99_s", gpu.p99},
                         {"gpu_memory_bytes", m.gpu_memory_bytes},
                         {"process_memory_bytes", m.process_memory_bytes},
                         {"load_time_s", m.load_time_s}};

    if (arguments.out.has_parent_path()) {
        fs::create_directories(arguments.out.parent_path());
    }
    {
        std::ofstream file(arguments.out, std::ios::binary | std::ios::trunc);
        // A device name need not be UTF-8: replace such bytes rather than fail.
        file << result.dump(2, ' ', false, ordered_json::error_handler_t::replace) << '\n';
        file.close(); // so that a failure to flush the last bytes is seen
        if (!file) {
            throw std::runtime_error("cannot write " + arguments.out.string());
        }
    }

    const auto ms = [](double s) { return fixed(s * 1e3, 2, "ms"); };
    const auto mb = [](std::uint64_t bytes) {
        return fixed(static_cast<double>(bytes) / 1e6, 1, "MB");
    };
    std::cout << "cs-bench: " << arguments.scene_name << ", Standard tier, " << arguments.run.width
              << "x" << arguments.run.height << ", " << arguments.run.frames << " frames on "
              << result["device"]["name"].get<std::string>() << " ("
              << result["machine"].get<std::string>() << ", " << result["cpu"].get<std::string>()
              << "), git " << cs_bench::git_revision << '\n'
              << "  frame time p50 " << ms(frame.p50) << ", p95 " << ms(frame.p95) << ", p99 "
              << ms(frame.p99) << '\n'
              << "  GPU time   p50 " << ms(gpu.p50) << ", p95 " << ms(gpu.p95) << ", p99 "
              << ms(gpu.p99) << '\n'
              << "  load " << ms(m.load_time_s) << ", GPU memory " << mb(m.gpu_memory_bytes)
              << ", process memory " << mb(m.process_memory_bytes) << '\n'
              << "  " << arguments.out.string() << '\n';
    return 0;
}

} // namespace

int main(int argc, char* argv[]) {
    try {
        if (argc == 2 && std::string_view(argv[1]) == "--device-report") {
            return print_device_report();
        }
        return run(parse_arguments(argc, argv));
    } catch (const UsageError& error) {
        std::cerr << "cs-bench: " << error.what() << "\n\n" << usage;
        return exit_usage;
    } catch (const cs::gpu::NoDeviceError& error) {
        std::cerr << "cs-bench: no Vulkan device: " << error.what() << '\n';
        return exit_failure;
    } catch (const std::exception& error) {
        std::cerr << "cs-bench: " << error.what() << '\n';
        return exit_failure;
    }
}
