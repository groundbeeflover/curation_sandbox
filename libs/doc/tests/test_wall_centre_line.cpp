// SPDX-License-Identifier: Apache-2.0

// A centre line for each wall (#174, M2-42): Wall::centre_line_m, written as the wall's
// "centreLine_m" when it is set and left out when it is not, so that every project written before
// it reads and writes as it did. It is checked as the project's centre line is, finite and greater
// than 0, and must be below the wall's height_m. The 140 to 160 cm of ADR 0006 is the UI's range,
// not the file's. The tests edit the skeleton scene's project.json (tests/scenes/skeleton/), whose
// four walls have none.

#include <cs/doc/components.hpp>
#include <cs/doc/document.hpp>
#include <cs/doc/project_io.hpp>

#include "temp_folder.hpp"

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <nlohmann/json.hpp>

#include <filesystem>
#include <fstream>
#include <limits>
#include <optional>
#include <sstream>
#include <string>
#include <string_view>

using namespace cs::doc;
using Catch::Matchers::ContainsSubstring;
using cs::doc::testing::TempFolder;

// Edits keep the file's key order.
using Json = nlohmann::ordered_json;

namespace {

std::string read_file(const std::filesystem::path& path) {
    std::ifstream in(path, std::ios::binary);
    REQUIRE(in);
    std::ostringstream text;
    text << in.rdbuf();
    return text.str();
}

std::filesystem::path skeleton_folder() {
    return std::filesystem::path(CS_SOURCE_DIR "/tests/scenes/skeleton");
}

std::string skeleton_text() {
    return read_file(skeleton_folder() / "project.json");
}

std::string every_component_text() {
    return read_file(
        std::filesystem::path(CS_SOURCE_DIR "/libs/doc/tests/data/every_component/project.json"));
}

// The index in "entities" of the wall labelled `label`. Found first and then required, rather
// than a FAIL after the loop: MSVC knows FAIL throws and rejects a return after it as unreachable
// (C4702), and GCC wants one.
std::size_t wall_index(const Json& project, std::string_view label) {
    const Json& entities = project.at("entities");
    std::size_t index = 0;
    for (; index < entities.size(); ++index) {
        const Json& entity = entities[index];
        // As a std::string: MSVC finds json == std::string_view ambiguous.
        if (entity.contains("wall") && entity["wall"].at("label").get<std::string>() == label) {
            break;
        }
    }
    INFO("no wall labelled " << label);
    REQUIRE(index < entities.size());
    return index;
}

// The skeleton's project.json with wall `label`'s centreLine_m set to `value`, where the canonical
// writer puts it (after thickness_m, in the order Wall declares its members), and the JSON path of
// that member.
struct Edited {
    std::string text;
    std::string json_path;
};

Edited with_centre_line(std::string_view label, const Json& value) {
    Json project = Json::parse(skeleton_text());
    const std::size_t i = wall_index(project, label);
    Json& wall = project["entities"][i]["wall"];
    Json edited = Json::object();
    for (const auto& [key, member] : wall.items()) {
        edited[key] = member;
        if (key == "thickness_m") {
            edited["centreLine_m"] = value;
        }
    }
    REQUIRE(edited.contains("centreLine_m"));
    wall = std::move(edited);
    return {project.dump(2) + "\n", "entities[" + std::to_string(i) + "].wall.centreLine_m"};
}

// Found first and then required, as wall_index.
const Wall& wall_labelled(const Document& document, std::string_view label) {
    const Wall* found = nullptr;
    for (const auto& [id, entity] : document.entities()) {
        if (entity.wall && entity.wall->label == label) {
            found = &*entity.wall;
            break;
        }
    }
    INFO("no wall labelled " << label);
    REQUIRE(found != nullptr);
    return *found;
}

void check_refused(const std::string& text, const std::string& json_path) {
    CAPTURE(json_path);
    try {
        parse_project_json(text);
        FAIL("accepted");
    } catch (const ProjectError& error) {
        CHECK(error.json_path() == json_path);
        CHECK_THAT(error.what(), ContainsSubstring(json_path));
    }
}

} // namespace

TEST_CASE("wall centre line: absent by default, so a wall uses the project's",
          "[doc][project_io]") {
    CHECK_FALSE(Wall{}.centre_line_m.has_value());
    const Document skeleton = parse_project_json(skeleton_text());
    for (const char* label : {"A", "B", "C", "D"}) {
        CAPTURE(label);
        CHECK_FALSE(wall_labelled(skeleton, label).centre_line_m.has_value());
    }
}

TEST_CASE("wall centre line: projects without it read and write byte for byte as before",
          "[doc][project_io]") {
    // The skeleton scene and the every-component fixture: every wall in them has none.
    const std::string skeleton = skeleton_text();
    CHECK(to_project_json(parse_project_json(skeleton)) == skeleton);
    CHECK(skeleton.find("\"centreLine_m\"") == skeleton.rfind("\"centreLine_m\"")); // settings'
    const std::string every_component = every_component_text();
    CHECK(to_project_json(parse_project_json(every_component)) == every_component);

    const TempFolder folder("wall_centre_line_absent");
    save_project_folder(load_project_folder(skeleton_folder()), folder.path());
    CHECK(read_file(folder.path() / "project.json") == skeleton);
}

TEST_CASE("wall centre line: read from and written to the wall's centreLine_m",
          "[doc][project_io]") {
    const Edited edited = with_centre_line("A", 1.45);
    const Document document = parse_project_json(edited.text);
    CHECK(wall_labelled(document, "A").centre_line_m == std::optional<double>{1.45});
    CHECK_FALSE(wall_labelled(document, "B").centre_line_m.has_value());

    // Written back in the canonical form: the same text, with the key after thickness_m, in the
    // order Wall declares its members.
    const std::string written = to_project_json(document);
    CHECK(written == edited.text);
    CHECK_THAT(written, ContainsSubstring("\"thickness_m\": 0.1,\n"
                                          "        \"centreLine_m\": 1.45,\n"));
    CHECK(parse_project_json(written).data() == document.data());
}

TEST_CASE("wall centre line: set in the document, it is saved and loaded back",
          "[doc][project_io]") {
    DocumentData data = parse_project_json(skeleton_text()).data();
    for (auto& [id, entity] : data.entities) {
        if (entity.wall && entity.wall->label == "C") {
            entity.wall->centre_line_m = 1.55;
        }
    }
    const TempFolder folder("wall_centre_line_saved");
    save_project_folder(Document(data), folder.path());
    const Document loaded = load_project_folder(folder.path());
    CHECK(loaded.data() == data);
    CHECK(wall_labelled(loaded, "C").centre_line_m == std::optional<double>{1.55});
}

TEST_CASE("wall centre line: a value not greater than 0, not finite or not a number is refused "
          "with its JSON path",
          "[doc][project_io]") {
    // As settings.centreLine_m is refused (test_project_io.cpp).
    const Json value =
        GENERATE(Json(0.0), Json(-0.0), Json(-1.5), Json("1.5"), Json(nullptr), Json::array({1.5}));
    CAPTURE(value.dump());
    const Edited edited = with_centre_line("B", value);
    check_refused(edited.text, edited.json_path);
}

TEST_CASE("wall centre line: a number too large for a double is refused, as the project's is",
          "[doc][project_io]") {
    // JSON has no infinity; a number beyond a double's range is the nearest it comes. The JSON
    // parser refuses it before the schema reads it, so the error gives no path, for the project's
    // centre line too.
    // A placeholder no other number in the file has, replaced by the literal.
    Edited edited = with_centre_line("A", 1.2345678);
    const std::string placeholder = "1.2345678";
    const std::size_t at = edited.text.find(placeholder);
    REQUIRE(at != std::string::npos);
    REQUIRE(edited.text.find(placeholder, at + 1) == std::string::npos);
    edited.text.replace(at, placeholder.size(), "1e400");
    CHECK_THROWS_AS(parse_project_json(edited.text), ProjectError);

    std::string settings = skeleton_text();
    const std::string setting = "\"centreLine_m\": 1.5,";
    REQUIRE(settings.find(setting) != std::string::npos);
    settings.replace(settings.find(setting), setting.size(), "\"centreLine_m\": 1e400,");
    CHECK_THROWS_AS(parse_project_json(settings), ProjectError);
}

TEST_CASE("wall centre line: saving one that is not finite or not positive throws and writes "
          "nothing",
          "[doc][project_io]") {
    const double bad = GENERATE(std::numeric_limits<double>::quiet_NaN(),
                                std::numeric_limits<double>::infinity(), 0.0, -1.5);
    CAPTURE(bad);
    DocumentData data = parse_project_json(skeleton_text()).data();
    for (auto& [id, entity] : data.entities) {
        if (entity.wall && entity.wall->label == "A") {
            entity.wall->centre_line_m = bad;
        }
    }
    const TempFolder folder("wall_centre_line_not_saved");
    CHECK_THROWS_AS(save_project_folder(Document(data), folder.path()), ProjectError);
    CHECK_FALSE(std::filesystem::exists(folder.path() / "project.json"));
    CHECK_FALSE(std::filesystem::exists(folder.path() / "project.json.tmp"));
}

TEST_CASE("wall centre line: at or above the wall's top it is refused with its JSON path",
          "[doc][project_io]") {
    // A work hung on it would have its centre off the wall (the review of #174). The skeleton's
    // walls are 3.5 m high.
    const double value = GENERATE(3.5, 3.5000000000000004, 3.6, 1e6);
    CAPTURE(value);
    const Edited edited = with_centre_line("C", value);
    check_refused(edited.text, edited.json_path);
    try {
        parse_project_json(edited.text);
    } catch (const ProjectError& error) {
        CHECK_THAT(error.what(), ContainsSubstring("height_m"));
    }
}

TEST_CASE("wall centre line: any finite value greater than 0 and below the wall's top is "
          "accepted; 140 to 160 cm is the UI's range, not the file's",
          "[doc][project_io]") {
    const double value = GENERATE(1.4, 1.6, 1e-9, 0.5, 3.0, 3.4999999999999996);
    CAPTURE(value);
    const Edited edited = with_centre_line("D", value);
    const Document document = parse_project_json(edited.text);
    CHECK(wall_labelled(document, "D").centre_line_m == std::optional<double>{value});
    CHECK(to_project_json(document) == edited.text);
}
