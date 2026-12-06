// SPDX-License-Identifier: Apache-2.0

// Project folders whose names are outside the Windows code page (issue M2-53). On MSVC,
// path::string() converts to the ANSI code page and throws std::system_error for any character
// outside it, so a project in such a folder could not be opened or saved at all. Loading and
// saving name the folder in UTF-8 instead, in their messages too.

#include <cs/doc/document.hpp>
#include <cs/doc/project_io.hpp>

#include "temp_folder.hpp"

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <filesystem>
#include <fstream>
#include <stdexcept>
#include <string>
#include <string_view>

using namespace cs::doc;
using Catch::Matchers::ContainsSubstring;
using cs::doc::testing::TempFolder;

namespace {

// Latin with diacritics, Greek and CJK: no single Windows code page holds all three.
constexpr std::u8string_view unicode_name = u8"Ångström Ω 項目";

std::string utf8(std::u8string_view text) {
    return {reinterpret_cast<const char*>(text.data()), text.size()};
}

std::filesystem::path skeleton_folder() {
    return std::filesystem::path(CS_SOURCE_DIR "/tests/scenes/skeleton");
}

} // namespace

TEST_CASE("a project saves to and loads from a folder named outside the Windows code page",
          "[doc][project_io]") {
    const TempFolder scratch("project_paths_round_trip");
    const std::filesystem::path folder = scratch.path() / unicode_name;
    const Document document = load_project_folder(skeleton_folder());

    save_project_folder(document, folder);
    REQUIRE(std::filesystem::is_regular_file(folder / "project.json"));
    CHECK(load_project_folder(folder) == document);

    // Saving over it again goes through project.json.tmp in the same folder.
    save_project_folder(document, folder);
    CHECK(load_project_folder(folder) == document);
}

TEST_CASE("a project that cannot be opened is named in UTF-8 in the message", "[doc][project_io]") {
    const TempFolder scratch("project_paths_missing");
    const std::filesystem::path folder = scratch.path() / unicode_name;
    try {
        (void)load_project_folder(folder);
        FAIL("load_project_folder opened a folder that does not exist");
    } catch (const std::runtime_error& error) {
        CHECK_THAT(error.what(), ContainsSubstring(utf8(unicode_name)));
    }
}

TEST_CASE("an invalid project.json in such a folder is named in UTF-8 in the message",
          "[doc][project_io]") {
    const TempFolder scratch("project_paths_invalid");
    const std::filesystem::path folder = scratch.path() / unicode_name;
    std::filesystem::create_directories(folder);
    {
        const Document document = load_project_folder(skeleton_folder());
        save_project_folder(document, folder);
    }
    // A project.json that is not JSON at all: the message names the file and its folder.
    {
        std::ofstream out(folder / "project.json", std::ios::binary | std::ios::trunc);
        out << "not json";
    }
    try {
        (void)load_project_folder(folder);
        FAIL("load_project_folder read a project.json that is not JSON");
    } catch (const ProjectError& error) {
        CHECK_THAT(error.what(), ContainsSubstring(utf8(unicode_name)));
    }
}
