// SPDX-License-Identifier: Apache-2.0

#pragma once

// Library definitions (ADR 0008): reusable definitions that entities refer to by LibraryId:
// fixture types, frame styles and finishes. A project stores copies of the definitions it uses,
// so that it opens identically on another machine; the built-in library that ships with the app
// (data/, one file per definition) has the same shape. Conventions as in components.hpp.

#include <cs/doc/components.hpp>

#include <cstddef>
#include <filesystem>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace cs::doc {

struct DocumentData; // document.hpp

// A fixture type: the light a kind of fitting emits. A generic spot is a cone given by lumens and
// two full angles, as in IES files; IES distributions arrive with milestone 3.
struct FixtureType {
    std::string name;
    double flux_lm = 0.0;                 // > 0: at dimming 1
    double beam_angle_rad = 0.0;          // > 0: full angle at 50% of the peak intensity
    double field_angle_rad = 0.0;         // >= beam_angle_rad: full angle at 10% of the peak
    double colour_temperature_k = 3000.0; // > 0
    bool operator==(const FixtureType&) const = default;
};

// A surface finish: a wall paint, a floor, a frame's gilding or stain (ADR 0003). Roughness is
// GGX perceptual roughness r (alpha = r^2), as in cs::material.
struct Finish {
    std::string name;
    // Each channel in [0, 1]: a dielectric's diffuse albedo; for a metal (metalness 1), its
    // reflectance at normal incidence (F0), as glTF's base colour.
    LinearRgb albedo;
    double roughness = 0.5; // 0 to 1
    double metalness = 0.0; // 0 to 1: 1 for gilding and bare metal
    bool operator==(const Finish&) const = default;
};

// A frame style (ADR 0003): a moulding profile swept around the work with mitred corners, its
// size, its finish, and the mat and glazing it comes with. A Framing names a style and may
// override its width, colour, mat and glazing (components.hpp).
struct FrameStyle {
    std::string name;
    // The moulding's cross-section, scaled by width_m and depth_m: a closed polygon of 3 to
    // max_profile_points points, without repeating the first at the end, that does not cross or
    // touch itself and encloses an area.
    // x runs across the member from its inner (sight) edge, 0, to its outer edge, 1; y from the
    // back, against the wall, 0, to the front, 1. Each coordinate is in [0, 1].
    std::vector<Vec2> profile;
    double width_m = 0.0; // > 0: the member's width, seen from the front
    double depth_m = 0.0; // > 0: from the wall to the frame's front
    // >= 0 and < width_m: how far the frame overlaps the work (or its mat). A Framing's own
    // width_m must be greater too, when the project's library holds the style.
    double rebate_m = 0.0;
    double gap_m = 0.0;     // >= 0: a floater's gap between the work and the frame; then rebate_m
                            // is 0
    LibraryId finish;       // a Finish in the same library
    std::optional<Mat> mat; // the mat the style comes with
    Glazing glazing = Glazing::none; // the glazing the style comes with
    bool operator==(const FrameStyle&) const = default;
};

// Whether `text` is a LibraryId (components.hpp): 1 to 128 characters from a-z, 0-9, '.', '_'
// and '-', starting with a letter or digit.
bool is_library_id(std::string_view text);

// Limits on a library, in a project file or a library folder.
inline constexpr std::size_t max_frame_styles = 10'000;
inline constexpr std::size_t max_finishes = 10'000;
inline constexpr std::size_t max_profile_points = 256;
inline constexpr std::size_t max_definition_file_bytes = 64 * 1024;

// In project.json, an object with one array per kind of definition, each element an object with
// "id" first and then the members in the order declared here, keyed as components.hpp describes:
// { "fixtureTypes": [ ... ], "frameStyles": [ ... ], "finishes": [ ... ] }. "frameStyles" and
// "finishes" are left out when empty, so a project without them reads and writes as before.
// A frame style's finish must be in the same library.
struct Library {
    std::map<LibraryId, FixtureType> fixture_types;
    std::map<LibraryId, FrameStyle> frame_styles;
    std::map<LibraryId, Finish> finishes;

    // nullptr when there is none with that id.
    const FixtureType* find_fixture_type(const LibraryId& id) const {
        const auto it = fixture_types.find(id);
        return it == fixture_types.end() ? nullptr : &it->second;
    }
    const FrameStyle* find_frame_style(const LibraryId& id) const {
        const auto it = frame_styles.find(id);
        return it == frame_styles.end() ? nullptr : &it->second;
    }
    const Finish* find_finish(const LibraryId& id) const {
        const auto it = finishes.find(id);
        return it == finishes.end() ? nullptr : &it->second;
    }

    bool operator==(const Library&) const = default;
};

// Reads a library folder such as the built-in data/: every <folder>/frames/*.json is a frame
// style and every <folder>/finishes/*.json a finish, so adding one is adding a file. The file's
// name without ".json" is the definition's id and must be a LibraryId; its text is one JSON
// object with the members a project.json library element has, without "id":
//
//   data/finishes/frame-oak.json: { "name": "Oak", "albedo": [0.4, 0.26, 0.14],
//                                   "roughness": 0.55, "metalness": 0.0 }
//
// Reading is as strict as for project.json (project_io.hpp), and each frame style's finish must
// be one of the folder's finishes. A name ending in ".JSON" or another case than ".json" is
// refused rather than skipped. Other files are ignored, and so is a missing frames/ or
// finishes/ folder. Throws ProjectError (project_io.hpp), whose what() is
// "<file>: <json path>: <problem>", for a definition that is invalid, larger than
// max_definition_file_bytes, or not a regular file (a link is refused), and for more than
// max_frame_styles or max_finishes files; std::runtime_error when the folder cannot be read.
Library load_library(const std::filesystem::path& folder);

// One definition file's text, read as load_library reads it, `where` naming it in messages; the
// finish a frame style names is not looked up. Throws ProjectError.
FrameStyle parse_frame_style(std::string_view text, const std::string& where);
Finish parse_finish(std::string_view text, const std::string& where);

// The definitions of `built_in` that the entities of `data` use and data.library lacks: the
// frame style of each Framing, with its finish; the finishes of walls and rooms; the fixture type
// of each luminaire. Adding them to the project's library makes the project open identically
// without the built-in library. A definition neither library holds is left out.
Library missing_definitions(const DocumentData& data, const Library& built_in);

} // namespace cs::doc
