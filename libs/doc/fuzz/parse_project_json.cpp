// SPDX-License-Identifier: Apache-2.0

// Feeds arbitrary bytes to the reader of project.json (parse_project_json, the reader
// load_project_folder uses): it may refuse them with ProjectError, but must never crash, leak,
// read out of bounds or recurse beyond its depth limit. A document it accepts must be written
// back (to_project_json) to text it reads again as the same document, and that text must be
// canonical: writing it once more gives the same bytes.
//
// Seeds worth starting from: tests/scenes/skeleton/project.json and
// libs/doc/tests/data/every_component/project.json.

#include <cs/doc/document.hpp>
#include <cs/doc/project_io.hpp>

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size) {
    const std::string_view text(reinterpret_cast<const char*>(data), size);
    bool accepted = false;
    try {
        const cs::doc::Document document = cs::doc::parse_project_json(text);
        accepted = true;
        const std::string written = cs::doc::to_project_json(document);
        const cs::doc::Document again = cs::doc::parse_project_json(written);
        if (!(again.data() == document.data()) || cs::doc::to_project_json(again) != written) {
            __builtin_trap(); // accepted, but not written back as the same document
        }
    } catch (const cs::doc::ProjectError&) {
        // Refused, as hostile input should be. Writing or rereading an accepted document is not.
        if (accepted) {
            __builtin_trap();
        }
    }
    return 0;
}
