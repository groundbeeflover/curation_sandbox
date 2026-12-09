// SPDX-License-Identifier: Apache-2.0

// Library definitions as data files (library.hpp, issue M2-06): load_library reading a folder of
// one file per frame style and finish, strictly, with errors naming the file and the JSON path;
// the six built-in frame styles of ADR 0003 in data/; a project storing copies of the
// definitions it uses (missing_definitions, project.json's "frameStyles" and "finishes").

#include <cs/doc/components.hpp>
#include <cs/doc/document.hpp>
#include <cs/doc/library.hpp>
#include <cs/doc/project_io.hpp>
#include <cs/doc/uuid.hpp>
#include <cs/doc/work.hpp>

#include "temp_folder.hpp"

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <nlohmann/json.hpp>

#include <array>
#include <cmath>
#include <cstddef>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <numbers>
#include <optional>
#include <set>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <system_error>
#include <vector>

using namespace cs::doc;
using Catch::Matchers::ContainsSubstring;
using Catch::Matchers::StartsWith;
using cs::doc::testing::TempFolder;

// Definitions are written as JSON in a fixed key order, as the files are.
using Json = nlohmann::ordered_json;

namespace {

// ---- Files -----------------------------------------------------------------------------------

// The built-in library that ships with the app.
std::filesystem::path built_in_folder() {
    return std::filesystem::path(CS_SOURCE_DIR "/data");
}

// The six MVP frame styles of ADR 0003, by id.
const std::array<std::string, 6> built_in_style_ids = {
    "gilt-cassetta", "dutch-ebonised-reverse", "nineteenth-century-hollow-gilt", "modern-oak-strip",
    "floater",       "works-on-paper",
};

std::string read_file(const std::filesystem::path& path) {
    std::ifstream in(path, std::ios::binary);
    REQUIRE(in);
    std::ostringstream text;
    text << in.rdbuf();
    return text.str();
}

void write_file(const std::filesystem::path& path, std::string_view text) {
    std::filesystem::create_directories(path.parent_path());
    std::ofstream out(path, std::ios::binary);
    REQUIRE(out);
    out.write(text.data(), static_cast<std::streamsize>(text.size()));
    REQUIRE(out);
}

std::string text_of(const Json& value) {
    return value.dump(2) + "\n";
}

// The ids of the *.json files directly in a folder.
std::set<std::string> json_ids_in(const std::filesystem::path& folder) {
    std::set<std::string> ids;
    for (const auto& entry : std::filesystem::directory_iterator(folder)) {
        if (entry.is_regular_file() && entry.path().extension() == ".json") {
            ids.insert(entry.path().stem().string());
        }
    }
    return ids;
}

// ---- Definitions -----------------------------------------------------------------------------

// A valid finish file: the example of library.hpp.
Json finish_json() {
    Json finish = Json::object();
    finish["name"] = "Oak";
    finish["albedo"] = Json::array({0.4, 0.26, 0.14});
    finish["roughness"] = 0.55;
    finish["metalness"] = 0.0;
    return finish;
}

const Finish finish_value{
    .name = "Oak", .albedo = {0.4, 0.26, 0.14}, .roughness = 0.55, .metalness = 0.0};

// A valid frame style file with every key, including the optional mat, in the documented order.
Json style_json(const std::string& finish = "frame-oak") {
    Json style = Json::object();
    style["name"] = "Test box";
    style["profile"] = Json::array({Json::array({0.0, 0.0}), Json::array({1.0, 0.0}),
                                    Json::array({1.0, 1.0}), Json::array({0.0, 1.0})});
    style["width_m"] = 0.05;
    style["depth_m"] = 0.03;
    style["rebate_m"] = 0.005;
    style["gap_m"] = 0.0;
    style["finish"] = finish;
    Json mat = Json::object();
    mat["border_m"] = 0.06;
    mat["bottomExtra_m"] = 0.01;
    mat["overlap_m"] = 0.004;
    mat["colour"] = Json::array({0.9, 0.88, 0.85});
    style["mat"] = mat;
    style["glazing"] = "antiReflectiveGlass";
    return style;
}

FrameStyle style_value(const std::string& finish = "frame-oak") {
    return FrameStyle{.name = "Test box",
                      .profile = {{0.0, 0.0}, {1.0, 0.0}, {1.0, 1.0}, {0.0, 1.0}},
                      .width_m = 0.05,
                      .depth_m = 0.03,
                      .rebate_m = 0.005,
                      .gap_m = 0.0,
                      .finish = finish,
                      .mat = Mat{.border_m = 0.06,
                                 .bottom_extra_m = 0.01,
                                 .overlap_m = 0.004,
                                 .colour = {0.9, 0.88, 0.85}},
                      .glazing = Glazing::anti_reflective_glass};
}

// A closed polygon of `count` points on a circle of radius 0.4 about (0.5, 0.5): inside [0, 1]
// and enclosing an area for any count of at least 3.
Json circle_profile(std::size_t count) {
    Json profile = Json::array();
    for (std::size_t i = 0; i < count; ++i) {
        const double angle =
            2.0 * std::numbers::pi * static_cast<double>(i) / static_cast<double>(count);
        profile.push_back(Json::array({0.5 + 0.4 * std::cos(angle), 0.5 + 0.4 * std::sin(angle)}));
    }
    return profile;
}

// A library folder: frames/<id>.json and finishes/<id>.json.
void write_finish(const std::filesystem::path& folder, const std::string& id, const Json& finish) {
    write_file(folder / "finishes" / (id + ".json"), text_of(finish));
}
void write_style(const std::filesystem::path& folder, const std::string& id, const Json& style) {
    write_file(folder / "frames" / (id + ".json"), text_of(style));
}

// ---- Rejections ------------------------------------------------------------------------------

// The ProjectError that parsing throws; nullopt if it parses. Any other exception escapes and
// fails the test: invalid input must fail with a ProjectError, not a library's own exception.
template <class Parse> std::optional<ProjectError> rejection_by(Parse parse) {
    try {
        (void)parse();
    } catch (const ProjectError& error) {
        return error;
    }
    return std::nullopt;
}

std::optional<ProjectError> finish_rejection(const Json& finish) {
    return rejection_by([&] { return parse_finish(text_of(finish), "test-finish.json"); });
}
std::optional<ProjectError> style_rejection(const Json& style) {
    return rejection_by([&] { return parse_frame_style(text_of(style), "test-style.json"); });
}
std::optional<ProjectError> load_rejection(const std::filesystem::path& folder) {
    return rejection_by([&] { return load_library(folder); });
}

// An error at exactly `path`, which what() names as "<where>: <json path>: <problem>".
void check_error_at(const std::optional<ProjectError>& error, const std::string& where,
                    const std::string& path) {
    INFO("expected a ProjectError at " << path << " in " << where);
    REQUIRE(error.has_value());
    CHECK(error->json_path() == path);
    CHECK_THAT(std::string(error->what()), StartsWith(where + ": " + path + ": "));
}

// An error somewhere under `prefix`, where the specification leaves the exact member open.
void check_error_under(const std::optional<ProjectError>& error, const std::string& where,
                       const std::string& prefix) {
    INFO("expected a ProjectError under " << prefix << " in " << where);
    REQUIRE(error.has_value());
    CHECK_THAT(error->json_path(), StartsWith(prefix));
    CHECK_THAT(std::string(error->what()), StartsWith(where + ": " + prefix));
}

void check_finish_rejected_at(const Json& finish, const std::string& path) {
    CAPTURE(finish.dump());
    check_error_at(finish_rejection(finish), "test-finish.json", path);
}
void check_style_rejected_at(const Json& style, const std::string& path) {
    CAPTURE(style.dump());
    check_error_at(style_rejection(style), "test-style.json", path);
}
void check_style_rejected_under(const Json& style, const std::string& prefix) {
    CAPTURE(style.dump());
    check_error_under(style_rejection(style), "test-style.json", prefix);
}

// load_library refused the folder for the file `file_name` (which what() names, possibly with
// its folder in front), at `path` when it is not empty.
void check_load_rejected(const std::filesystem::path& folder, const std::string& file_name,
                         const std::string& path) {
    INFO("expected load_library to refuse " << file_name << " at '" << path << "'");
    const std::optional<ProjectError> error = load_rejection(folder);
    REQUIRE(error.has_value());
    const std::string what = error->what();
    CHECK_THAT(what, ContainsSubstring(file_name));
    if (!path.empty()) {
        CHECK(error->json_path() == path);
        CHECK_THAT(what, ContainsSubstring(file_name + ": " + path + ": "));
    }
}

// ---- Documents -------------------------------------------------------------------------------

Uuid uuid(std::string_view text) {
    const std::optional<Uuid> id = Uuid::parse(text);
    REQUIRE(id.has_value());
    return *id;
}

Uuid entity_id(std::size_t n) {
    char text[48]; // 24 characters, up to 16 hex digits and the null: room for any size_t
    std::snprintf(text, sizeof text, "01932f5e-8a00-7000-8000-%012zx", n + 1);
    return uuid(text);
}
Uuid work_id(std::size_t n) {
    char text[48]; // 24 characters, up to 16 hex digits and the null: room for any size_t
    std::snprintf(text, sizeof text, "01932f5e-7f00-7000-8000-%012zx", n + 1);
    return uuid(text);
}

// A valid document: one wall, and one framed exhibit on it per style id, each showing a work of
// its own. Its library is empty.
DocumentData framed_exhibits(const std::vector<std::string>& style_ids) {
    DocumentData data;
    Entity& wall = data.entities[entity_id(0)];
    wall.name = "Wall A";
    wall.wall = Wall{.start_m = {0.0, 0.0},
                     .end_m = {20.0, 0.0},
                     .height_m = 3.5,
                     .thickness_m = 0.2,
                     .finish_a = std::nullopt,
                     .finish_b = std::nullopt,
                     .label = "A"};
    for (std::size_t i = 0; i < style_ids.size(); ++i) {
        Work& work = data.works[work_id(i)];
        work.number = std::to_string(i + 1);
        work.title = "Work " + std::to_string(i + 1);
        work.form.width_m = 0.5;
        work.form.height_m = 0.4;
        work.material.preset = "oil-canvas-gloss";

        Entity& exhibit = data.entities[entity_id(i + 1)];
        exhibit.name = work.title;
        exhibit.exhibit = Exhibit{.work = work_id(i)};
        exhibit.framing = Framing{.style = style_ids[i],
                                  .width_m = std::nullopt,
                                  .colour = std::nullopt,
                                  .mat = std::nullopt,
                                  .glazing = std::nullopt};
        exhibit.placement = OnWall{.wall = entity_id(0),
                                   .face = WallFace::a,
                                   .distance_m = 1.0 + 2.0 * static_cast<double>(i),
                                   .centre_height_m = 1.5,
                                   .stand_off_m = 0.0};
    }
    return data;
}

// The shoelace formula: twice the signed area of a closed polygon.
double twice_signed_area(const std::vector<Vec2>& points) {
    double sum = 0.0;
    for (std::size_t i = 0; i < points.size(); ++i) {
        const Vec2& a = points[i];
        const Vec2& b = points[(i + 1) % points.size()];
        sum += a.x * b.y - b.x * a.y;
    }
    return sum;
}

bool in_unit_interval(double value) {
    return std::isfinite(value) && value >= 0.0 && value <= 1.0;
}

const Library& built_in_library() {
    static const Library library = load_library(built_in_folder());
    return library;
}

} // namespace

// ---- The built-in library --------------------------------------------------------------------

TEST_CASE("load_library reads every frame style and finish file of the built-in library",
          "[doc][library]") {
    // Acceptance criterion 1: every data/frames/*.json and data/finishes/*.json, each by its
    // file name, and nothing else.
    const Library& library = built_in_library();

    std::set<std::string> style_ids;
    for (const auto& [id, style] : library.frame_styles) {
        style_ids.insert(id);
    }
    CHECK(style_ids == json_ids_in(built_in_folder() / "frames"));

    std::set<std::string> finish_ids;
    for (const auto& [id, finish] : library.finishes) {
        finish_ids.insert(id);
    }
    CHECK(finish_ids == json_ids_in(built_in_folder() / "finishes"));
}

TEST_CASE("the built-in library's definitions are what parse_frame_style and parse_finish read "
          "from their files",
          "[doc][library]") {
    // Acceptance criterion 1: load_library reads each file as the parse functions do.
    const Library& library = built_in_library();
    for (const auto& [id, style] : library.frame_styles) {
        CAPTURE(id);
        const std::filesystem::path file = built_in_folder() / "frames" / (id + ".json");
        CHECK(parse_frame_style(read_file(file), file.string()) == style);
    }
    for (const auto& [id, finish] : library.finishes) {
        CAPTURE(id);
        const std::filesystem::path file = built_in_folder() / "finishes" / (id + ".json");
        CHECK(parse_finish(read_file(file), file.string()) == finish);
    }
}

TEST_CASE("the six MVP frame styles ship, each with a profile, width, depth, rebate and a frame "
          "finish that resolves",
          "[doc][library]") {
    // Acceptance criterion 2.
    const Library& library = built_in_library();
    for (const std::string& id : built_in_style_ids) {
        CAPTURE(id);
        CHECK(std::filesystem::is_regular_file(built_in_folder() / "frames" / (id + ".json")));
        const FrameStyle* style = library.find_frame_style(id);
        REQUIRE(style != nullptr);
        CHECK_FALSE(style->name.empty());
        CHECK(style->width_m > 0.0);
        CHECK(style->depth_m > 0.0);
        CHECK(style->rebate_m >= 0.0);
        CHECK(style->rebate_m < style->width_m);
        CHECK(style->gap_m >= 0.0);

        // Its frame finish ships as data/finishes/frame-<name>.json.
        CHECK_THAT(style->finish, StartsWith("frame-"));
        CHECK(std::filesystem::is_regular_file(built_in_folder() / "finishes" /
                                               (style->finish + ".json")));
        CHECK(library.find_finish(style->finish) != nullptr);
    }
}

TEST_CASE("every built-in profile has 3 to max_profile_points points in [0, 1] enclosing an area",
          "[doc][library]") {
    // Acceptance criterion 2, with the profile's rules from library.hpp.
    for (const auto& [id, style] : built_in_library().frame_styles) {
        CAPTURE(id);
        CHECK(style.profile.size() >= 3);
        CHECK(style.profile.size() <= max_profile_points);
        for (const Vec2& point : style.profile) {
            CAPTURE(point.x, point.y);
            CHECK(in_unit_interval(point.x));
            CHECK(in_unit_interval(point.y));
        }
        // Not repeating the first point at the end.
        REQUIRE_FALSE(style.profile.empty());
        CHECK_FALSE(style.profile.front() == style.profile.back());
        // The unit square has area 1; a profile thinner than 1% of it would be a sliver no real
        // moulding has, so the area is checked well above rounding.
        CHECK(std::abs(twice_signed_area(style.profile)) > 2.0 * 0.01);
    }
}

TEST_CASE("the built-in frame styles have ADR 0003's dimensions", "[doc][library]") {
    // Acceptance criterion 2. The files write these values as literals such as 0.1, which read
    // back as the same double as the C++ literal, so they compare exactly.
    const Library& library = built_in_library();
    struct Expected {
        std::string id;
        double width_m;
        double depth_m;
    };
    // ADR 0003: gilt cassetta 10 cm by 5 cm, Dutch ebonised reverse 9 by 5, nineteenth-century
    // hollow gilt 10 by 6, modern oak strip 2 by 4; each overlapping the work by a 5 mm rebate.
    const std::vector<Expected> moulded = {
        {"gilt-cassetta", 0.10, 0.05},
        {"dutch-ebonised-reverse", 0.09, 0.05},
        {"nineteenth-century-hollow-gilt", 0.10, 0.06},
        {"modern-oak-strip", 0.02, 0.04},
    };
    for (const Expected& expected : moulded) {
        CAPTURE(expected.id);
        const FrameStyle* style = library.find_frame_style(expected.id);
        REQUIRE(style != nullptr);
        CHECK(style->width_m == expected.width_m);
        CHECK(style->depth_m == expected.depth_m);
        CHECK(style->rebate_m == 0.005);
        CHECK(style->gap_m == 0.0);
        CHECK_FALSE(style->mat.has_value());
    }

    SECTION("the floater stands 1 cm off the work, without a rebate") {
        const FrameStyle* floater = library.find_frame_style("floater");
        REQUIRE(floater != nullptr);
        CHECK(floater->gap_m == 0.01);
        CHECK(floater->rebate_m == 0.0);
        CHECK_FALSE(floater->mat.has_value());
    }

    SECTION("works on paper: a 2 cm strip, an 8 cm mat 1.5 cm deeper at the bottom, and "
            "anti-reflective glass") {
        const FrameStyle* paper = library.find_frame_style("works-on-paper");
        REQUIRE(paper != nullptr);
        CHECK(paper->width_m == 0.02);
        CHECK(paper->rebate_m == 0.005);
        CHECK(paper->glazing == Glazing::anti_reflective_glass);
        REQUIRE(paper->mat.has_value());
        CHECK(paper->mat->border_m == 0.08);
        CHECK(paper->mat->bottom_extra_m == 0.015);
        CHECK(paper->mat->overlap_m == 0.004);
        CHECK(in_unit_interval(paper->mat->colour.r));
        CHECK(in_unit_interval(paper->mat->colour.g));
        CHECK(in_unit_interval(paper->mat->colour.b));
    }
}

TEST_CASE("the built-in finishes have albedo, roughness and metalness in [0, 1]",
          "[doc][library]") {
    // The owner's addition: finishes are the first albedos read from files, and are checked
    // where they are imported.
    for (const auto& [id, finish] : built_in_library().finishes) {
        CAPTURE(id);
        CHECK_FALSE(finish.name.empty());
        CHECK(in_unit_interval(finish.albedo.r));
        CHECK(in_unit_interval(finish.albedo.g));
        CHECK(in_unit_interval(finish.albedo.b));
        CHECK(in_unit_interval(finish.roughness));
        CHECK(in_unit_interval(finish.metalness));
    }
}

// ---- Reading definitions ---------------------------------------------------------------------

TEST_CASE("parse_finish and parse_frame_style read every member", "[doc][library]") {
    CHECK(parse_finish(text_of(finish_json()), "frame-oak.json") == finish_value);
    CHECK(parse_frame_style(text_of(style_json()), "test-box.json") == style_value());

    SECTION("without a mat") {
        Json style = style_json();
        style.erase("mat");
        style["glazing"] = "none";
        FrameStyle expected = style_value();
        expected.mat = std::nullopt;
        expected.glazing = Glazing::none;
        CHECK(parse_frame_style(text_of(style), "test-box.json") == expected);
    }
    SECTION("a floater: a gap and no rebate") {
        Json style = style_json();
        style["rebate_m"] = 0.0;
        style["gap_m"] = 0.01;
        const FrameStyle read = parse_frame_style(text_of(style), "floater.json");
        CHECK(read.rebate_m == 0.0);
        CHECK(read.gap_m == 0.01);
    }
    SECTION("every glazing") {
        const std::vector<std::pair<std::string, Glazing>> glazings = {
            {"none", Glazing::none},
            {"floatGlass", Glazing::float_glass},
            {"lowIronGlass", Glazing::low_iron_glass},
            {"acrylic", Glazing::acrylic},
            {"antiReflectiveGlass", Glazing::anti_reflective_glass},
            {"antiReflectiveAcrylic", Glazing::anti_reflective_acrylic},
            {"nonGlareGlass", Glazing::non_glare_glass},
        };
        for (const auto& [text, glazing] : glazings) {
            CAPTURE(text);
            Json style = style_json();
            style["glazing"] = text;
            CHECK(parse_frame_style(text_of(style), "test-box.json").glazing == glazing);
        }
    }
}

TEST_CASE("parse_frame_style does not look up the finish it names", "[doc][library]") {
    // library.hpp: "the finish a frame style names is not looked up".
    CHECK(parse_frame_style(text_of(style_json("frame-nowhere")), "test-box.json").finish ==
          "frame-nowhere");
}

TEST_CASE("a finish with an albedo channel outside [0, 1] is refused, naming the file and the "
          "JSON path",
          "[doc][library]") {
    // The owner's comment: 1.2 and -0.1 are refused, with a message naming the file and path.
    SECTION("parse_finish") {
        Json finish = finish_json();
        finish["albedo"][0] = 1.2;
        check_finish_rejected_at(finish, "albedo[0]");
        const std::optional<ProjectError> error = finish_rejection(finish);
        REQUIRE(error.has_value());
        CHECK_THAT(std::string(error->what()), ContainsSubstring("1.2"));

        finish = finish_json();
        finish["albedo"][2] = -0.1;
        check_finish_rejected_at(finish, "albedo[2]");

        finish = finish_json();
        finish["albedo"][1] = 1.2;
        check_finish_rejected_at(finish, "albedo[1]");
    }
    SECTION("load_library") {
        for (const double channel : {1.2, -0.1}) {
            CAPTURE(channel);
            const TempFolder folder("library_albedo_out_of_range");
            Json finish = finish_json();
            finish["albedo"][0] = channel;
            write_finish(folder.path(), "frame-bad", finish);
            check_load_rejected(folder.path(), "frame-bad.json", "albedo[0]");
        }
    }
    SECTION("0 and 1 are accepted") {
        Json finish = finish_json();
        finish["albedo"] = Json::array({0.0, 1.0, 0.0});
        CHECK(parse_finish(text_of(finish), "edge.json").albedo == LinearRgb{0.0, 1.0, 0.0});
    }
}

TEST_CASE("a finish's albedo that is not finite is refused", "[doc][library]") {
    // The owner's comment: "or not finite". JSON has no NaN or infinity; a number too large for a
    // double is the way a file can try to give one. Where it is refused (the parser or the range
    // check) is left open, so only the error's type and file are checked.
    const std::optional<ProjectError> error = rejection_by([] {
        return parse_finish("{\"name\": \"Hot\", \"albedo\": [1e999, 0.5, 0.5], \"roughness\": "
                            "0.5, \"metalness\": 0.0}\n",
                            "frame-hot.json");
    });
    REQUIRE(error.has_value());
    CHECK_THAT(std::string(error->what()), StartsWith("frame-hot.json: "));
}

TEST_CASE("a finish's roughness and metalness outside [0, 1] are refused", "[doc][library]") {
    for (const char* key : {"roughness", "metalness"}) {
        CAPTURE(key);
        for (const double value : {-0.1, 1.5}) {
            Json finish = finish_json();
            finish[key] = value;
            check_finish_rejected_at(finish, key);
        }
        for (const double value : {0.0, 1.0}) {
            Json finish = finish_json();
            finish[key] = value;
            CHECK_NOTHROW(parse_finish(text_of(finish), "edge.json"));
        }
    }
}

TEST_CASE("an unknown key in a definition is refused with its JSON path", "[doc][library]") {
    Json finish = finish_json();
    finish["gloss"] = 60.0;
    check_finish_rejected_at(finish, "gloss");

    // The id is the file's name; a file does not repeat it.
    finish = finish_json();
    finish["id"] = "frame-oak";
    check_finish_rejected_at(finish, "id");

    Json style = style_json();
    style["colour"] = Json::array({0.5, 0.4, 0.2});
    check_style_rejected_at(style, "colour");

    style = style_json();
    style["id"] = "test-box";
    check_style_rejected_at(style, "id");

    style = style_json();
    style["mat"]["window_m"] = 0.01;
    check_style_rejected_at(style, "mat.window_m");
}

TEST_CASE("a missing key in a definition is refused with its JSON path", "[doc][library]") {
    // As in project.json, the path is the missing member's own. Every key is required but "mat".
    for (const char* key : {"name", "albedo", "roughness", "metalness"}) {
        CAPTURE(key);
        Json finish = finish_json();
        REQUIRE(finish.erase(key) == 1);
        check_finish_rejected_at(finish, key);
    }
    for (const char* key :
         {"name", "profile", "width_m", "depth_m", "rebate_m", "gap_m", "finish", "glazing"}) {
        CAPTURE(key);
        Json style = style_json();
        REQUIRE(style.erase(key) == 1);
        check_style_rejected_at(style, key);
    }
    for (const char* key : {"border_m", "bottomExtra_m", "overlap_m", "colour"}) {
        CAPTURE(key);
        Json style = style_json();
        REQUIRE(style["mat"].erase(key) == 1);
        check_style_rejected_at(style, std::string("mat.") + key);
    }
}

TEST_CASE("a value of the wrong type in a definition is refused with its JSON path",
          "[doc][library]") {
    Json finish = finish_json();
    finish["roughness"] = "0.5";
    check_finish_rejected_at(finish, "roughness");
    finish = finish_json();
    finish["name"] = 3;
    check_finish_rejected_at(finish, "name");
    finish = finish_json();
    finish["albedo"] = "oak";
    check_finish_rejected_at(finish, "albedo");
    finish = finish_json();
    finish["albedo"] = Json::array({0.4, 0.26}); // two channels
    CAPTURE(finish.dump());
    check_error_under(finish_rejection(finish), "test-finish.json", "albedo");

    Json style = style_json();
    style["width_m"] = "0.05";
    check_style_rejected_at(style, "width_m");
    style = style_json();
    style["glazing"] = "frosted";
    check_style_rejected_at(style, "glazing");
    style = style_json();
    style["mat"] = Json::array();
    check_style_rejected_at(style, "mat");
    style = style_json();
    style["finish"] = "Frame Oak"; // not a LibraryId
    check_style_rejected_at(style, "finish");

    // A definition that is not an object is at fault as a whole.
    const std::optional<ProjectError> error =
        rejection_by([] { return parse_finish("[]\n", "test-finish.json"); });
    REQUIRE(error.has_value());
    CHECK(error->json_path().empty());
    CHECK_THAT(std::string(error->what()), StartsWith("test-finish.json: "));
}

TEST_CASE("a frame style's sizes out of range are refused with their JSON path", "[doc][library]") {
    // library.hpp: width_m > 0, depth_m > 0, 0 <= rebate_m < width_m, gap_m >= 0; for the mat
    // (components.hpp) border_m > 0, bottom_extra_m >= 0, overlap_m >= 0, colour channels >= 0.
    const std::vector<std::pair<std::string, double>> at_top_level = {
        {"width_m", 0.0},     {"width_m", -0.05}, {"depth_m", 0.0},
        {"rebate_m", -0.001}, {"gap_m", -0.01},
    };
    for (const auto& [key, value] : at_top_level) {
        CAPTURE(key, value);
        Json style = style_json();
        style[key] = value;
        check_style_rejected_at(style, key);
    }
    const std::vector<std::pair<std::string, double>> in_mat = {
        {"border_m", 0.0},
        {"bottomExtra_m", -0.01},
        {"overlap_m", -0.001},
    };
    for (const auto& [key, value] : in_mat) {
        CAPTURE(key, value);
        Json style = style_json();
        style["mat"][key] = value;
        check_style_rejected_at(style, "mat." + key);
    }
    Json style = style_json();
    style["mat"]["colour"][0] = -0.1;
    check_style_rejected_at(style, "mat.colour[0]");

    SECTION("a rebate as wide as the member") {
        // A relation between two members: either may be named.
        style = style_json();
        style["rebate_m"] = 0.05; // = width_m
        const std::optional<ProjectError> error = style_rejection(style);
        REQUIRE(error.has_value());
        CHECK((error->json_path() == "rebate_m" || error->json_path() == "width_m"));
    }
    SECTION("a gap together with a rebate") {
        // library.hpp: a floater's gap, "then rebate_m is 0".
        style = style_json();
        style["gap_m"] = 0.01;
        style["rebate_m"] = 0.005;
        const std::optional<ProjectError> error = style_rejection(style);
        REQUIRE(error.has_value());
        CHECK((error->json_path() == "rebate_m" || error->json_path() == "gap_m"));
    }
}

TEST_CASE("a frame style's profile must have 3 to max_profile_points points in [0, 1] enclosing "
          "an area",
          "[doc][library]") {
    SECTION("a point outside [0, 1]") {
        Json style = style_json();
        style["profile"][1] = Json::array({1.5, 0.0});
        check_style_rejected_under(style, "profile[1]");
        style = style_json();
        style["profile"][2] = Json::array({1.0, -0.1});
        check_style_rejected_under(style, "profile[2]");
    }
    SECTION("a point with three coordinates") {
        Json style = style_json();
        style["profile"][0] = Json::array({0.0, 0.0, 0.0});
        check_style_rejected_under(style, "profile[0]");
    }
    SECTION("2 points") {
        Json style = style_json();
        style["profile"] = Json::array({Json::array({0.0, 0.0}), Json::array({1.0, 1.0})});
        check_style_rejected_under(style, "profile");
    }
    SECTION("no points") {
        Json style = style_json();
        style["profile"] = Json::array();
        check_style_rejected_under(style, "profile");
    }
    SECTION("3 points in a line, enclosing nothing") {
        Json style = style_json();
        style["profile"] = Json::array(
            {Json::array({0.0, 0.0}), Json::array({0.5, 0.5}), Json::array({1.0, 1.0})});
        check_style_rejected_under(style, "profile");
    }
    SECTION("one more than max_profile_points") {
        Json style = style_json();
        style["profile"] = circle_profile(max_profile_points + 1);
        check_style_rejected_under(style, "profile");
    }
    SECTION("3 points and max_profile_points points are accepted") {
        Json style = style_json();
        style["profile"] = Json::array(
            {Json::array({0.0, 0.0}), Json::array({1.0, 0.0}), Json::array({0.0, 1.0})});
        CHECK(parse_frame_style(text_of(style), "triangle.json").profile.size() == 3);
        style["profile"] = circle_profile(max_profile_points);
        CHECK(parse_frame_style(text_of(style), "round.json").profile.size() == max_profile_points);
    }
}

TEST_CASE("a name longer than max_string_bytes is refused", "[doc][library]") {
    // Reading is as strict as for project.json, whose strings are at most max_string_bytes.
    Json finish = finish_json();
    finish["name"] = std::string(max_string_bytes + 1, 'a');
    check_finish_rejected_at(finish, "name");
    finish["name"] = std::string(max_string_bytes, 'a');
    CHECK_NOTHROW(parse_finish(text_of(finish), "long.json"));
}

// ---- Library folders -------------------------------------------------------------------------

TEST_CASE("a style file added to a library folder is found without code changes",
          "[doc][library]") {
    // Acceptance criterion 4: a copy of the built-in library, plus one new style and its finish.
    const TempFolder folder("library_added_style");
    std::filesystem::create_directories(folder.path());
    std::filesystem::copy(built_in_folder() / "frames", folder.path() / "frames",
                          std::filesystem::copy_options::recursive);
    std::filesystem::copy(built_in_folder() / "finishes", folder.path() / "finishes",
                          std::filesystem::copy_options::recursive);
    REQUIRE(load_library(folder.path()) == built_in_library());

    write_finish(folder.path(), "frame-test-red", finish_json());
    write_style(folder.path(), "test-box", style_json("frame-test-red"));

    const Library library = load_library(folder.path());
    const FrameStyle* added = library.find_frame_style("test-box");
    REQUIRE(added != nullptr);
    CHECK(*added == style_value("frame-test-red"));
    REQUIRE(library.find_finish("frame-test-red") != nullptr);
    CHECK(*library.find_finish("frame-test-red") == finish_value);

    // Everything else is as before.
    CHECK(library.frame_styles.size() == built_in_library().frame_styles.size() + 1);
    CHECK(library.finishes.size() == built_in_library().finishes.size() + 1);
    for (const std::string& id : built_in_style_ids) {
        CAPTURE(id);
        REQUIRE(library.find_frame_style(id) != nullptr);
        CHECK(*library.find_frame_style(id) == *built_in_library().find_frame_style(id));
    }
}

TEST_CASE("load_library reads a minimal folder of its own", "[doc][library]") {
    const TempFolder folder("library_minimal");
    write_finish(folder.path(), "frame-oak", finish_json());
    write_style(folder.path(), "test-box", style_json("frame-oak"));

    Library expected;
    expected.frame_styles["test-box"] = style_value("frame-oak");
    expected.finishes["frame-oak"] = finish_value;
    CHECK(load_library(folder.path()) == expected);
}

TEST_CASE("load_library reads a folder named outside the Windows code page", "[doc][library]") {
    // Issue M2-53: path::string() throws on Windows for such a name; load_library names its files
    // with cs::path_text instead.
    const TempFolder scratch("library_unicode_folder");
    const std::filesystem::path folder = scratch.path() / u8"Ångström Ω 項目";
    write_finish(folder, "frame-oak", finish_json());
    write_style(folder, "test-box", style_json("frame-oak"));

    Library expected;
    expected.frame_styles["test-box"] = style_value("frame-oak");
    expected.finishes["frame-oak"] = finish_value;
    CHECK(load_library(folder) == expected);
}

TEST_CASE("load_library names the file and the JSON path of an invalid definition",
          "[doc][library]") {
    // Acceptance criterion 1.
    SECTION("a frame style") {
        const TempFolder folder("library_invalid_style");
        write_finish(folder.path(), "frame-oak", finish_json());
        Json style = style_json();
        style["depth_m"] = -0.03;
        write_style(folder.path(), "bad-style", style);
        check_load_rejected(folder.path(), "bad-style.json", "depth_m");
    }
    SECTION("a finish") {
        const TempFolder folder("library_invalid_finish");
        Json finish = finish_json();
        finish["roughness"] = 2.0;
        write_finish(folder.path(), "frame-bad", finish);
        check_load_rejected(folder.path(), "frame-bad.json", "roughness");
    }
    SECTION("an unknown key") {
        const TempFolder folder("library_unknown_key");
        Json finish = finish_json();
        finish["sheen"] = 0.1;
        write_finish(folder.path(), "frame-bad", finish);
        check_load_rejected(folder.path(), "frame-bad.json", "sheen");
    }
    SECTION("a missing key") {
        const TempFolder folder("library_missing_key");
        write_finish(folder.path(), "frame-oak", finish_json());
        Json style = style_json();
        style.erase("width_m");
        write_style(folder.path(), "bad-style", style);
        check_load_rejected(folder.path(), "bad-style.json", "width_m");
    }
    SECTION("text that is not JSON") {
        // A syntax error gives a line and column instead of a path.
        const TempFolder folder("library_not_json");
        write_file(folder.path() / "finishes" / "frame-broken.json", "{ \"name\": \"Oak\",\n");
        const std::optional<ProjectError> error = load_rejection(folder.path());
        REQUIRE(error.has_value());
        CHECK(error->json_path().empty());
        CHECK_THAT(std::string(error->what()), ContainsSubstring("frame-broken.json"));
    }
    SECTION("an empty file") {
        const TempFolder folder("library_empty_file");
        write_file(folder.path() / "finishes" / "frame-empty.json", "");
        check_load_rejected(folder.path(), "frame-empty.json", "");
    }
}

TEST_CASE("load_library refuses a frame style whose finish the folder lacks", "[doc][library]") {
    // library.hpp: "each frame style's finish must be one of the folder's finishes".
    const TempFolder folder("library_missing_finish");
    write_finish(folder.path(), "frame-oak", finish_json());
    write_style(folder.path(), "test-box", style_json("frame-walnut"));
    check_load_rejected(folder.path(), "test-box.json", "finish");

    SECTION("also when the folder has no finishes/ at all") {
        std::filesystem::remove_all(folder.path() / "finishes");
        check_load_rejected(folder.path(), "test-box.json", "finish");
    }
}

TEST_CASE("load_library refuses a file whose name is not a library id", "[doc][library]") {
    // A LibraryId is 1 to 128 characters from a-z, 0-9, '.', '_' and '-', starting with a letter
    // or digit (components.hpp). Where in the file the fault lies is left open.
    const std::vector<std::string> bad_names = {
        "Frame-Oak",           // capitals
        "frame oak",           // a space
        "-frame-oak",          // starts with '-'
        "_frame",              // starts with '_'
        std::string(129, 'a'), // too long
    };
    for (const std::string& name : bad_names) {
        CAPTURE(name);
        const TempFolder folder("library_bad_file_name");
        write_finish(folder.path(), name, finish_json());
        check_load_rejected(folder.path(), name + ".json", "");
    }
    for (const std::string& name : bad_names) {
        CAPTURE(name);
        const TempFolder folder("library_bad_style_file_name");
        write_finish(folder.path(), "frame-oak", finish_json());
        write_style(folder.path(), name, style_json("frame-oak"));
        check_load_rejected(folder.path(), name + ".json", "");
    }

    // The longest id and the other allowed characters are accepted.
    const TempFolder folder("library_good_file_names");
    const std::string longest(128, 'z');
    write_finish(folder.path(), longest, finish_json());
    write_finish(folder.path(), "9.frame_oak-2", finish_json());
    const Library library = load_library(folder.path());
    CHECK(library.find_finish(longest) != nullptr);
    CHECK(library.find_finish("9.frame_oak-2") != nullptr);
}

TEST_CASE("load_library refuses a definition file larger than max_definition_file_bytes",
          "[doc][library]") {
    // A valid finish padded with trailing spaces, so that only the size is wrong.
    const auto write_padded = [](const std::filesystem::path& file, std::size_t size) {
        std::string text = text_of(finish_json());
        REQUIRE(text.size() < size);
        text.append(size - text.size(), ' ');
        write_file(file, text);
        REQUIRE(std::filesystem::file_size(file) == size);
    };

    SECTION("one byte over the limit") {
        const TempFolder folder("library_file_too_large");
        write_padded(folder.path() / "finishes" / "frame-large.json",
                     max_definition_file_bytes + 1);
        check_load_rejected(folder.path(), "frame-large.json", "");
    }
    SECTION("a frame style one byte over the limit") {
        const TempFolder folder("library_style_too_large");
        write_finish(folder.path(), "frame-oak", finish_json());
        std::string text = text_of(style_json("frame-oak"));
        text.append(max_definition_file_bytes + 1 - text.size(), ' ');
        write_file(folder.path() / "frames" / "large-style.json", text);
        check_load_rejected(folder.path(), "large-style.json", "");
    }
    SECTION("exactly at the limit") {
        const TempFolder folder("library_file_at_limit");
        write_padded(folder.path() / "finishes" / "frame-large.json", max_definition_file_bytes);
        const Library library = load_library(folder.path());
        REQUIRE(library.find_finish("frame-large") != nullptr);
        CHECK(*library.find_finish("frame-large") == finish_value);
    }
}

TEST_CASE("load_library ignores files that are not .json and folders inside frames/ and finishes/",
          "[doc][library]") {
    // library.hpp: "Other files are ignored". The pattern is <folder>/frames/*.json, so a
    // subfolder's files are not read either.
    const TempFolder folder("library_other_files");
    write_finish(folder.path(), "frame-oak", finish_json());
    write_style(folder.path(), "test-box", style_json("frame-oak"));
    write_file(folder.path() / "frames" / "README.md", "# Frame styles\n");
    write_file(folder.path() / "frames" / "test-box.json.bak", "not JSON at all");
    write_file(folder.path() / "frames" / "notes.txt", "{ \"unknown\": 1 }\n");
    write_file(folder.path() / "finishes" / "frame-oak.json~", "an editor's backup");
    write_file(folder.path() / "finishes" / "frame-oak", "no extension");
    write_file(folder.path() / "frames" / "nested" / "Not An Id.json", "not JSON at all");
    write_file(folder.path() / "other" / "frame-x.json", "not JSON at all");
    write_file(folder.path() / "library.json", "not JSON at all");

    Library expected;
    expected.frame_styles["test-box"] = style_value("frame-oak");
    expected.finishes["frame-oak"] = finish_value;
    CHECK(load_library(folder.path()) == expected);
}

TEST_CASE("load_library gives empty maps for a missing frames/ or finishes/ folder",
          "[doc][library]") {
    SECTION("no frames/") {
        const TempFolder folder("library_no_frames");
        write_finish(folder.path(), "frame-oak", finish_json());
        const Library library = load_library(folder.path());
        CHECK(library.frame_styles.empty());
        CHECK(library.finishes.size() == 1);
        CHECK(library.find_finish("frame-oak") != nullptr);
    }
    SECTION("neither") {
        const TempFolder folder("library_empty_folder");
        std::filesystem::create_directories(folder.path());
        CHECK(load_library(folder.path()) == Library{});
    }
    SECTION("both empty") {
        const TempFolder folder("library_empty_subfolders");
        std::filesystem::create_directories(folder.path() / "frames");
        std::filesystem::create_directories(folder.path() / "finishes");
        CHECK(load_library(folder.path()) == Library{});
    }
}

#ifndef _WIN32
TEST_CASE("load_library refuses a definition that is a symbolic link", "[doc][library]") {
    // library.hpp: "not a regular file (a link is refused)". A library folder from elsewhere
    // must not make the app read a file outside it.
    const TempFolder folder("library_symbolic_link");
    const std::filesystem::path outside = folder.path() / "outside" / "frame-oak.json";
    write_file(outside, text_of(finish_json()));
    std::filesystem::create_directories(folder.path() / "library" / "finishes");
    std::error_code error;
    std::filesystem::create_symlink(
        outside, folder.path() / "library" / "finishes" / "frame-linked.json", error);
    if (error) {
        SKIP("symbolic links cannot be made here: " << error.message());
    }
    check_load_rejected(folder.path() / "library", "frame-linked.json", "");
}
#endif

// ---- Projects storing copies -----------------------------------------------------------------

TEST_CASE("missing_definitions finds a frame style with its finish when the project lacks them",
          "[doc][library]") {
    // Acceptance criterion 3 and library.hpp: the frame style of each Framing, with its finish.
    const Library& built_in = built_in_library();
    const DocumentData data = framed_exhibits({"gilt-cassetta"});
    const FrameStyle* style = built_in.find_frame_style("gilt-cassetta");
    REQUIRE(style != nullptr);
    REQUIRE(built_in.find_finish(style->finish) != nullptr);

    Library expected;
    expected.frame_styles["gilt-cassetta"] = *style;
    expected.finishes[style->finish] = *built_in.find_finish(style->finish);
    CHECK(missing_definitions(data, built_in) == expected);
}

TEST_CASE("missing_definitions finds the finishes of walls and rooms and the fixture types of "
          "luminaires, and leaves out what neither library holds",
          "[doc][library]") {
    // library.hpp: "the frame style of each Framing, with its finish; the finishes of walls and
    // rooms; the fixture type of each luminaire ... A definition neither library holds is left
    // out." A built-in library of its own, so that wall finishes and fixture types exist.
    Library built_in;
    built_in.finishes["frame-oak"] = finish_value;
    built_in.finishes["frame-unused"] = finish_value;
    built_in.finishes["wall-white"] = Finish{.name = "White", .albedo = {0.8, 0.8, 0.8}};
    built_in.finishes["wall-grey"] = Finish{.name = "Grey", .albedo = {0.3, 0.3, 0.3}};
    built_in.finishes["floor-oak"] = Finish{.name = "Oak floor", .albedo = {0.3, 0.2, 0.1}};
    built_in.finishes["ceiling-white"] = Finish{.name = "Ceiling", .albedo = {0.85, 0.85, 0.85}};
    built_in.frame_styles["test-box"] = style_value("frame-oak");
    built_in.frame_styles["unused-style"] = style_value("frame-unused");
    built_in.fixture_types["spot-800"] = FixtureType{.name = "Spot 800",
                                                     .flux_lm = 800.0,
                                                     .beam_angle_rad = 0.4,
                                                     .field_angle_rad = 0.7,
                                                     .colour_temperature_k = 3000.0};
    built_in.fixture_types["unused-type"] = built_in.fixture_types["spot-800"];

    DocumentData data = framed_exhibits({"test-box", "test-box"});
    data.entities.at(entity_id(0)).wall->finish_a = "wall-white";
    data.entities.at(entity_id(0)).wall->finish_b = "wall-nowhere"; // in neither library
    Entity& room = data.entities[entity_id(10)];
    room.name = "Gallery";
    room.room = Room{.outline_m = {{0.0, 0.0}, {20.0, 0.0}, {20.0, 8.0}, {0.0, 8.0}},
                     .floor_height_m = 0.0,
                     .ceiling_height_m = 3.5,
                     .floor_finish = "floor-oak",
                     .ceiling_finish = "ceiling-white"};
    Entity& spot = data.entities[entity_id(11)];
    spot.name = "Spot";
    spot.placement = OnCeiling{.room = entity_id(10), .position_m = {2.0, 2.0}};
    spot.luminaire = Luminaire{.fixture_type = "spot-800",
                               .dimming = 1.0,
                               .aim = AimAtPoint{.point_m = {2.0, 0.0, 1.5}},
                               .colour_temperature_k = std::nullopt};

    SECTION("a project holding none of them") {
        Library expected;
        expected.frame_styles["test-box"] = built_in.frame_styles.at("test-box");
        expected.finishes["frame-oak"] = built_in.finishes.at("frame-oak");
        expected.finishes["wall-white"] = built_in.finishes.at("wall-white");
        expected.finishes["floor-oak"] = built_in.finishes.at("floor-oak");
        expected.finishes["ceiling-white"] = built_in.finishes.at("ceiling-white");
        expected.fixture_types["spot-800"] = built_in.fixture_types.at("spot-800");
        CHECK(missing_definitions(data, built_in) == expected);
    }
    SECTION("a project holding some of them: only the rest") {
        // The project's copies may differ from the built-in ones; they are the project's own.
        data.library.frame_styles["test-box"] = style_value("frame-oak");
        data.library.frame_styles["test-box"].width_m = 0.07;
        data.library.finishes["frame-oak"] = finish_value;
        data.library.finishes["wall-white"] =
            Finish{.name = "Our white", .albedo = {0.7, 0.7, 0.7}};
        Library expected;
        expected.finishes["floor-oak"] = built_in.finishes.at("floor-oak");
        expected.finishes["ceiling-white"] = built_in.finishes.at("ceiling-white");
        expected.fixture_types["spot-800"] = built_in.fixture_types.at("spot-800");
        CHECK(missing_definitions(data, built_in) == expected);
    }
    SECTION("a project holding all of them: nothing") {
        data.library = missing_definitions(data, built_in);
        CHECK(missing_definitions(data, built_in) == Library{});
    }
    SECTION("an empty built-in library: nothing") {
        CHECK(missing_definitions(data, Library{}) == Library{});
    }
}

TEST_CASE("a project storing copies of the six built-in styles saves and loads to the same frames "
          "without the built-in library",
          "[doc][library]") {
    // Acceptance criterion 3.
    const Library& built_in = built_in_library();
    const std::vector<std::string> styles(built_in_style_ids.begin(), built_in_style_ids.end());
    DocumentData data = framed_exhibits(styles);
    data.library = missing_definitions(data, built_in);
    REQUIRE(data.library.frame_styles.size() == 6);
    const Document document(data);

    const TempFolder folder("library_project_copies");
    save_project_folder(document, folder.path());
    const Document loaded = load_project_folder(folder.path());
    CHECK(loaded == document);

    // Every framed exhibit resolves its style and finish from the project alone, to the
    // built-in definitions.
    for (const auto& entry : loaded.entities()) {
        const Entity& entity = entry.second;
        if (!entity.framing) {
            continue;
        }
        CAPTURE(entity.framing->style);
        const FrameStyle* style = loaded.library().find_frame_style(entity.framing->style);
        REQUIRE(style != nullptr);
        CHECK(*style == *built_in.find_frame_style(entity.framing->style));
        const Finish* finish = loaded.library().find_finish(style->finish);
        REQUIRE(finish != nullptr);
        CHECK(*finish == *built_in.find_finish(style->finish));
    }

    // Nothing is missing, whatever the built-in library holds: none at all, an empty folder, or
    // the full one.
    CHECK(missing_definitions(loaded.data(), Library{}) == Library{});
    const TempFolder empty("library_project_empty_built_in");
    std::filesystem::create_directories(empty.path());
    CHECK(missing_definitions(loaded.data(), load_library(empty.path())) == Library{});
    CHECK(missing_definitions(loaded.data(), built_in) == Library{});

    // Saving again writes the same bytes.
    const std::string first = read_file(folder.path() / "project.json");
    save_project_folder(loaded, folder.path());
    CHECK(read_file(folder.path() / "project.json") == first);
}

TEST_CASE("project.json writes frameStyles and finishes with \"id\" first, only when not empty",
          "[doc][library]") {
    // library.hpp: one array per kind of definition, each element with "id" first and then the
    // members in declaration order; "frameStyles" and "finishes" left out when empty.
    const Json empty = Json::parse(to_project_json(Document{}));
    CHECK_FALSE(empty["library"].contains("frameStyles"));
    CHECK_FALSE(empty["library"].contains("finishes"));

    DocumentData data = framed_exhibits({"test-box"});
    data.library.frame_styles["test-box"] = style_value("frame-oak");
    data.library.finishes["frame-oak"] = finish_value;
    const Json written = Json::parse(to_project_json(Document(data)));
    const Json& library = written["library"];
    REQUIRE(library.contains("frameStyles"));
    REQUIRE(library.contains("finishes"));

    std::vector<std::string> keys;
    for (const auto& item : library.items()) {
        keys.push_back(item.key());
    }
    CHECK(keys == std::vector<std::string>{"fixtureTypes", "frameStyles", "finishes"});

    REQUIRE(library["frameStyles"].size() == 1);
    Json expected_style = Json::object();
    expected_style["id"] = "test-box";
    const Json style_file = style_json("frame-oak");
    for (const auto& [key, value] : style_file.items()) {
        expected_style[key] = value;
    }
    CHECK(library["frameStyles"][0] == expected_style);
    keys.clear();
    for (const auto& item : library["frameStyles"][0].items()) {
        keys.push_back(item.key());
    }
    CHECK(keys == std::vector<std::string>{"id", "name", "profile", "width_m", "depth_m",
                                           "rebate_m", "gap_m", "finish", "mat", "glazing"});

    REQUIRE(library["finishes"].size() == 1);
    keys.clear();
    for (const auto& item : library["finishes"][0].items()) {
        keys.push_back(item.key());
    }
    CHECK(keys == std::vector<std::string>{"id", "name", "albedo", "roughness", "metalness"});
    CHECK(library["finishes"][0]["id"] == "frame-oak");

    // Only frame styles, or only finishes: the other array is left out.
    data.library.frame_styles.clear();
    const Json finishes_only = Json::parse(to_project_json(Document(data)));
    CHECK_FALSE(finishes_only["library"].contains("frameStyles"));
    CHECK(finishes_only["library"].contains("finishes"));
}

TEST_CASE("a project's frame style must name a finish in the project's library", "[doc][library]") {
    // library.hpp: "A frame style's finish must be in the same library." to_project_json writes
    // without checking; reading and saving refuse it.
    DocumentData data = framed_exhibits({"test-box"});
    data.library.frame_styles["test-box"] = style_value("frame-walnut");
    data.library.finishes["frame-oak"] = finish_value;
    const Document document(data);

    const std::string text = to_project_json(document);
    const std::optional<ProjectError> error =
        rejection_by([&] { return parse_project_json(text); });
    REQUIRE(error.has_value());
    CHECK(error->json_path() == "library.frameStyles[0].finish");

    const TempFolder folder("library_project_dangling_finish");
    CHECK_THROWS_AS(save_project_folder(document, folder.path()), ProjectError);
    CHECK_FALSE(std::filesystem::exists(folder.path() / "project.json"));
}

TEST_CASE("a project's definitions are read as strictly as a library file's", "[doc][library]") {
    // library.hpp: the members a project.json library element has are a data file's, plus "id".
    DocumentData data = framed_exhibits({"test-box"});
    data.library.frame_styles["test-box"] = style_value("frame-oak");
    data.library.finishes["frame-oak"] = finish_value;
    const Json valid = Json::parse(to_project_json(Document(data)));
    REQUIRE(parse_project_json(text_of(valid)) == Document(data));

    const auto check_rejected = [](const Json& document, const std::string& path) {
        CAPTURE(path);
        const std::optional<ProjectError> error =
            rejection_by([&] { return parse_project_json(text_of(document)); });
        REQUIRE(error.has_value());
        CHECK(error->json_path() == path);
        CHECK_THAT(std::string(error->what()), StartsWith("project.json: " + path + ": "));
    };

    Json document = valid;
    document["library"]["finishes"][0]["albedo"][0] = 1.2;
    check_rejected(document, "library.finishes[0].albedo[0]");

    document = valid;
    document["library"]["finishes"][0]["albedo"][1] = -0.1;
    check_rejected(document, "library.finishes[0].albedo[1]");

    document = valid;
    document["library"]["frameStyles"][0]["profile"] =
        Json::array({Json::array({0.0, 0.0}), Json::array({1.0, 1.0})});
    {
        const std::optional<ProjectError> error =
            rejection_by([&] { return parse_project_json(text_of(document)); });
        REQUIRE(error.has_value());
        CHECK_THAT(error->json_path(), StartsWith("library.frameStyles[0].profile"));
    }

    document = valid;
    document["library"]["frameStyles"][0]["bevel_m"] = 0.01;
    check_rejected(document, "library.frameStyles[0].bevel_m");

    document = valid;
    document["library"]["frameStyles"][0].erase("id");
    check_rejected(document, "library.frameStyles[0].id");

    document = valid;
    document["library"]["finishes"][0]["id"] = "Frame Oak";
    check_rejected(document, "library.finishes[0].id");
}

// ---- Review of the pull request ----------------------------------------------------------------

TEST_CASE("a frame style's profile must not cross or touch itself", "[doc][library]") {
    SECTION("two edges cross, although the net area is positive") {
        Json style = style_json();
        style["profile"] =
            Json::array({Json::array({0.0, 0.2}), Json::array({1.0, 0.2}), Json::array({1.0, 1.0}),
                         Json::array({0.5, 0.0}), Json::array({0.0, 1.0})});
        check_style_rejected_at(style, "profile");
        CHECK_THAT(std::string(style_rejection(style)->what()),
                   ContainsSubstring("must not cross or touch itself"));
    }
    SECTION("a point lies on an edge that is not its neighbour") {
        Json style = style_json();
        style["profile"] =
            Json::array({Json::array({0.0, 0.0}), Json::array({1.0, 0.0}), Json::array({0.0, 0.5}),
                         Json::array({1.0, 1.0}), Json::array({0.0, 1.0})});
        check_style_rejected_at(style, "profile");
    }
    SECTION("a concave profile that does not cross itself is accepted") {
        Json style = style_json();
        style["profile"] =
            Json::array({Json::array({0.0, 0.0}), Json::array({1.0, 0.0}), Json::array({1.0, 1.0}),
                         Json::array({0.5, 0.3}), Json::array({0.0, 1.0})});
        CHECK_FALSE(style_rejection(style).has_value());
    }
}

TEST_CASE("a definition file whose name ends in .JSON is refused, not skipped", "[doc][library]") {
    const TempFolder folder("library_upper_case_extension");
    write_finish(folder.path(), "frame-oak", finish_json());
    write_file(folder.path() / "frames" / "test-box.JSON", text_of(style_json()));
    const std::optional<ProjectError> error = load_rejection(folder.path());
    REQUIRE(error.has_value());
    CHECK_THAT(std::string(error->what()), ContainsSubstring("test-box.JSON"));
    CHECK_THAT(std::string(error->what()), ContainsSubstring("in lower case"));
}

TEST_CASE("a framing's own width must be greater than its style's rebate when the project holds "
          "the style",
          "[doc][library]") {
    DocumentData data = framed_exhibits({"modern-oak-strip"});
    data.library = missing_definitions(data, built_in_library());
    REQUIRE(data.library.find_frame_style("modern-oak-strip")->rebate_m == 0.005);
    Framing& framing = *data.entities.at(entity_id(1)).framing;

    framing.width_m = 0.005;
    std::optional<ProjectError> error =
        rejection_by([&] { return parse_project_json(to_project_json(Document(data))); });
    check_error_at(error, "project.json", "entities[1].framing.width_m");

    framing.width_m = 0.006;
    CHECK(parse_project_json(to_project_json(Document(data))) == Document(data));

    // Without the style in the project's library there is no rebate to compare with.
    framing.width_m = 0.001;
    data.library = Library{};
    CHECK(parse_project_json(to_project_json(Document(data))) == Document(data));
}
