// SPDX-License-Identifier: Apache-2.0

// Feeds arbitrary bytes to parse_typed_value, the reader of the measurements box, in both display
// units: it may refuse them, but must never crash, read out of bounds, or return a value that is
// not finite. A value it returns, shown with format_length and read again, must come back within
// half the last digit shown, unless its text is longer than parse_typed_value reads (about
// 1e60 m and beyond) or it is too long for the unit (format_length gives "inf").

#include <cs/editor/length_text.hpp>
#include <cs/editor/tool.hpp>

#include <cs/doc/document.hpp>

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <optional>
#include <string>
#include <string_view>

namespace {

void check(std::string_view text, cs::doc::DisplayUnits units) {
    const std::optional<cs::editor::TypedValue> typed = cs::editor::parse_typed_value(text, units);
    if (!typed) {
        return;
    }
    if (!std::isfinite(typed->value_m)) {
        std::abort();
    }
    const std::string shown = cs::editor::format_length(typed->value_m, units);
    const std::optional<cs::editor::TypedValue> again = cs::editor::parse_typed_value(shown, units);
    if (!again) {
        // Only text too long to read, or a length beyond what the unit can show ("inf cm").
        if (shown.size() <= cs::editor::max_typed_text_bytes &&
            shown.find("inf") == std::string::npos) {
            std::abort();
        }
        return;
    }
    // Half a millimetre, or half a hundredth of an inch, with room for the unit's rounding.
    const double half_digit_m = units == cs::doc::DisplayUnits::inches ? 0.0254 * 0.005 : 0.0005;
    if (!(std::abs(again->value_m - typed->value_m) <=
          half_digit_m * (1.0 + 1e-9) + std::abs(typed->value_m) * 1e-15)) {
        std::abort();
    }
}

} // namespace

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size) {
    const std::string_view text(reinterpret_cast<const char*>(data), size);
    check(text, cs::doc::DisplayUnits::centimetres);
    check(text, cs::doc::DisplayUnits::inches);
    return 0;
}
