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

bool is_library_id(std::string_view text) {
    const auto lower_or_digit = [](char c) {
        return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9');
    };
    return !text.empty() && text.size() <= 128 && lower_or_digit(text.front()) &&
           std::all_of(text.begin(), text.end(), [&](char c) {
               return lower_or_digit(c) || c == '.' || c == '_' || c == '-';
           });
}

// The text of a definition file, refusing a link, anything but a regular file, and a file over
// max_definition_file_bytes before reading it.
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

// Reads every <folder>/<kind>/*.json into `out`, in order of file name, with `parse`.
template <class T, class Parse>
void load_definitions(const fs::path& folder, std::string_view kind, std::size_t max_count,
                      Parse parse, std::map<LibraryId, T>& out) {
    const fs::path directory = folder / kind;
    std::error_code error;
    if (!fs::exists(fs::symlink_status(directory, error))) {
        return;
    }
    if (!fs::is_directory(fs::symlink_status(directory, error))) {
        throw std::runtime_error("cannot read " + path_text(directory) + ": not a folder");
    }
    std::vector<fs::path> files;
    for (const fs::directory_entry& entry : fs::directory_iterator(directory)) {
        if (entry.path().extension() == ".json") {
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
    const auto need_finish = [&](const std::optional<LibraryId>& id) {
        if (id && !data.library.find_finish(*id)) {
            if (const Finish* finish = built_in.find_finish(*id)) {
                missing.finishes.emplace(*id, *finish);
            }
        }
    };
    for (const auto& [_, entity] : data.entities) {
        if (entity.wall) {
            need_finish(entity.wall->finish_a);
            need_finish(entity.wall->finish_b);
        }
        if (entity.room) {
            need_finish(entity.room->floor_finish);
            need_finish(entity.room->ceiling_finish);
        }
        if (entity.framing && !data.library.find_frame_style(entity.framing->style)) {
            if (const FrameStyle* style = built_in.find_frame_style(entity.framing->style)) {
                missing.frame_styles.emplace(entity.framing->style, *style);
                need_finish(style->finish);
            }
        }
        if (entity.luminaire && !data.library.find_fixture_type(entity.luminaire->fixture_type)) {
            if (const FixtureType* type =
                    built_in.find_fixture_type(entity.luminaire->fixture_type)) {
                missing.fixture_types.emplace(entity.luminaire->fixture_type, *type);
            }
        }
    }
    return missing;
}

} // namespace cs::doc
