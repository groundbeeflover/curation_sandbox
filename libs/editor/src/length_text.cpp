// SPDX-License-Identifier: Apache-2.0

#include <cs/editor/length_text.hpp>

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <cstddef>
#include <system_error>

namespace cs::editor {

namespace {

constexpr std::string_view spaces = " \t";

std::string_view trim(std::string_view text) {
    const std::size_t first = text.find_first_not_of(spaces);
    if (first == std::string_view::npos) {
        return {};
    }
    return text.substr(first, text.find_last_not_of(spaces) + 1 - first);
}

char lower(char c) {
    return c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c;
}

// A unit's length in metres as a fraction at most 1, divided first so that no finite number
// overflows: "160 cm" is the double nearest 1.6.
struct Unit {
    std::string_view name;
    double numerator;
    double denominator;
    int decimals = 0; // shown by format_length, for the display units
    double to_metres(double number) const { return number / denominator * numerator; }
    double from_metres(double length_m) const { return length_m / numerator * denominator; }
};
constexpr Unit metre{"m", 1.0, 1.0};
constexpr Unit centimetre{"cm", 1.0, 100.0, 1}; // to a millimetre
constexpr Unit millimetre{"mm", 1.0, 1000.0};
constexpr Unit inch{"in", 254.0, 10000.0, 2}; // to a hundredth
constexpr std::array typed_units{metre, centimetre, millimetre, inch};

const Unit& display_unit(doc::DisplayUnits units) {
    return units == doc::DisplayUnits::inches ? inch : centimetre;
}

} // namespace

std::optional<double> parse_length(std::string_view text, doc::DisplayUnits bare_units) {
    if (text.size() > max_length_text_bytes) {
        return std::nullopt;
    }
    std::string_view rest = trim(text);

    // std::from_chars takes no '+', and would take "inf" and "nan": the number must start with a
    // digit or the decimal point, after its sign.
    bool negative = false;
    if (!rest.empty() && (rest.front() == '+' || rest.front() == '-')) {
        negative = rest.front() == '-';
        rest.remove_prefix(1);
    }
    if (rest.empty() || !((rest.front() >= '0' && rest.front() <= '9') || rest.front() == '.')) {
        return std::nullopt;
    }
    double number = 0.0;
    const auto [end, error] = std::from_chars(rest.data(), rest.data() + rest.size(), number);
    if (error != std::errc{}) {
        return std::nullopt; // not a number, or out of a double's range
    }
    rest = trim(rest.substr(static_cast<std::size_t>(end - rest.data())));

    const Unit* unit = &display_unit(bare_units);
    if (!rest.empty()) {
        const auto named = std::ranges::find_if(typed_units, [rest](const Unit& candidate) {
            return std::ranges::equal(rest, candidate.name, {}, lower);
        });
        if (named == typed_units.end()) {
            return std::nullopt;
        }
        unit = &*named;
    }
    // Finite: from_chars refuses what a double cannot hold, and no unit is longer than a metre.
    return unit->to_metres(negative ? -number : number);
}

std::string format_length(double length_m, doc::DisplayUnits units) {
    const Unit& unit = display_unit(units);
    const std::string suffix = " " + std::string(unit.name);
    if (std::isnan(length_m)) {
        return "nan" + suffix;
    }
    // Room for the longest fixed text of a double: 309 digits, a sign, a point and the decimals,
    // so to_chars never runs out of it.
    std::array<char, 320> buffer{};
    const char* const end =
        std::to_chars(buffer.data(), buffer.data() + buffer.size(), unit.from_metres(length_m),
                      std::chars_format::fixed, unit.decimals)
            .ptr;
    std::string text(static_cast<const char*>(buffer.data()), end);
    if (text.find('.') != std::string::npos) {
        text.erase(text.find_last_not_of('0') + 1);
        if (text.back() == '.') {
            text.pop_back();
        }
    }
    if (text == "-0") {
        text = "0";
    }
    return text + suffix;
}

} // namespace cs::editor
