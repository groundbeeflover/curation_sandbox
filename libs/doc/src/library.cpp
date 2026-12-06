// SPDX-License-Identifier: Apache-2.0

// Library folders: one JSON file per definition, found by listing frames/ and finishes/. The
// files are parsed by parse_frame_style and parse_finish, which live in project_io.cpp beside the
// schema they share with project.json.

#include <cs/doc/document.hpp>
#include <cs/doc/library.hpp>
#include <cs/doc/project_io.hpp>

#include <algorithm>
#include <fstream>
#include <string>
#include <system_error>
#include <utility>
#include <vector>

namespace cs::doc {

namespace {

namespace fs = std::filesystem;

// The path in UTF-8, for messages: path::string() throws on Windows for a name outside the code
// page.
std::string path_text(const fs::path& path) {
    const std::u8string text = path.u8string();
    return std::string(text.begin(), text.end());
}

// The text of a definition file, refusing a link, anything but a regular file, and a file over
// max_definition_file_bytes before reading it. The check and the open are two steps, so a link
// put in between is followed; a library folder is the app's own or the user's, not shared, and
// the read stays within the size found.
std::string read_definition_file(const fs::path& file, const std::string& where) {
    std::error_code error;
    const fs::file_status status = fs::symlink_status(file, error);
    if (error || !fs::is_regular_file(status)) {
        throw ProjectError(where, "", "not a regular file");
    }
    const auto size = fs::file_size(file, error);
    if (error) {
        throw std::runtime_error("cannot read " + where + ": " + error.message());
    }
    if (size > max_definition_file_bytes) {
        throw ProjectError(where, "",
                           "larger than " + std::to_string(max_definition_file_bytes) + " bytes");
    }
    std::ifstream in(file, std::ios::binary);
    std::string text(static_cast<std::size_t>(size), '\0');
    in.read(text.data(), static_cast<std::streamsize>(text.size()));
    if (!in || in.peek() != std::ifstream::traits_type::eof()) {
        throw std::runtime_error("cannot read " + where);
    }
    return text;
}

// The extension is ".json" in any case: ".json", ".JSON", ".Json".
bool is_json_in_any_case(const fs::path& file) {
    const std::string extension = path_text(file.extension());
    return extension.size() == 5 &&
           std::equal(extension.begin(), extension.end(), ".json", [](char c, char lower) {
               return (c >= 'A' && c <= 'Z' ? c - 'A' + 'a' : c) == lower;
           });
}

// Reads every <folder>/<kind>/*.json into `out`, in order of file name, with `parse`. A name
// ending in ".JSON" or another case is refused rather than skipped, so it is not lost silently.
template <class T, class Parse>
void load_definitions(const fs::path& folder, std::string_view kind, std::size_t max_count,
                      Parse parse, std::map<LibraryId, T>& out) {
    const fs::path directory = folder / kind;
    std::error_code error;
    const fs::file_status status = fs::symlink_status(directory, error);
    if (status.type() == fs::file_type::not_found) {
        return;
    }
    if (error) {
        throw std::runtime_error("cannot read " + path_text(directory) + ": " + error.message());
    }
    if (!fs::is_directory(status)) {
        throw std::runtime_error("cannot read " + path_text(directory) + ": not a folder");
    }
    std::vector<fs::path> files;
    for (const fs::directory_entry& entry : fs::directory_iterator(directory)) {
        if (is_json_in_any_case(entry.path())) {
            if (files.size() == max_count) {
                throw ProjectError(path_text(directory), "",
                                   "more than " + std::to_string(max_count) + " definitions");
            }
            files.push_back(entry.path());
        }
    }
    std::sort(files.begin(), files.end());
    for (const fs::path& file : files) {
        const std::string where = path_text(file);
        if (file.extension() != ".json") {
            throw ProjectError(where, "", "the file's name must end in \".json\", in lower case");
        }
        const std::string id = path_text(file.stem());
        if (!is_library_id(id)) {
            throw ProjectError(where, "",
                               "the file's name must be a library id: 1 to 128 characters from "
                               "a-z, 0-9, '.', '_' and '-', starting with a letter or digit");
        }
        out.emplace(id, parse(read_definition_file(file, where), where));
    }
}

} // namespace

Library load_library(const std::filesystem::path& folder) {
    std::error_code error;
    if (!fs::is_directory(folder, error)) {
        throw std::runtime_error("cannot read the library " + path_text(folder) + ": not a folder");
    }
    Library library;
    load_definitions(folder, "frames", max_frame_styles, parse_frame_style, library.frame_styles);
    load_definitions(folder, "finishes", max_finishes, parse_finish, library.finishes);
    for (const auto& [id, style] : library.frame_styles) {
        if (!library.find_finish(style.finish)) {
            throw ProjectError(path_text(folder / "frames" / (id + ".json")), "finish",
                               "the library has no finish \"" + style.finish + '"');
        }
    }
    return library;
}

Library missing_definitions(const DocumentData& data, const Library& built_in) {
    Library missing;
    // Copies the definition `id` from `from` into `out` when `project` lacks it; returns the copy,
    // or nullptr.
    const auto copy = [](const auto& id, const auto& project, const auto& from, auto& out) {
        const auto it = from.find(id);
        return project.contains(id) || it == from.end()
                   ? nullptr
                   : &out.try_emplace(id, it->second).first->second;
    };
    const auto copy_finish = [&](const std::optional<LibraryId>& id) {
        if (id) {
            copy(*id, data.library.finishes, built_in.finishes, missing.finishes);
        }
    };
    for (const auto& [_, entity] : data.entities) {
        if (entity.wall) {
            copy_finish(entity.wall->finish_a);
            copy_finish(entity.wall->finish_b);
        }
        if (entity.room) {
            copy_finish(entity.room->floor_finish);
            copy_finish(entity.room->ceiling_finish);
        }
        if (entity.framing) {
            if (const FrameStyle* style = copy(entity.framing->style, data.library.frame_styles,
                                               built_in.frame_styles, missing.frame_styles)) {
                copy_finish(style->finish);
            }
        }
        if (entity.luminaire) {
            copy(entity.luminaire->fixture_type, data.library.fixture_types, built_in.fixture_types,
                 missing.fixture_types);
        }
    }
    return missing;
}

} // namespace cs::doc
