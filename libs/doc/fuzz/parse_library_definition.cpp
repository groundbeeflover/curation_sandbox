// SPDX-License-Identifier: Apache-2.0

// Feeds arbitrary bytes to the readers of library definition files (load_library's frame styles
// and finishes): they may refuse them with ProjectError, but must never crash, leak, read out of
// bounds or recurse beyond their depth limit.

#include <cs/doc/library.hpp>
#include <cs/doc/project_io.hpp>

#include <cstddef>
#include <cstdint>
#include <string_view>

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size) {
    const std::string_view text(reinterpret_cast<const char*>(data), size);
    try {
        const cs::doc::FrameStyle style = cs::doc::parse_frame_style(text, "fuzz.json");
        volatile std::size_t points = style.profile.size();
        (void)points;
    } catch (const cs::doc::ProjectError&) {
        // Refused, as hostile input should be.
    }
    try {
        const cs::doc::Finish finish = cs::doc::parse_finish(text, "fuzz.json");
        volatile double roughness = finish.roughness;
        (void)roughness;
    } catch (const cs::doc::ProjectError&) {
    }
    return 0;
}
