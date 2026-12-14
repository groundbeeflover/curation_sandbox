// SPDX-License-Identifier: Apache-2.0

#include <cs/editor/tool.hpp>

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <cstddef>
#include <string>
#include <string_view>
#include <system_error>

namespace cs::editor {

namespace {

constexpr std::string_view spaces = " \t";

std::string_view trim_left(std::string_view text) {
    const std::size_t first = text.find_first_not_of(spaces);
    return first == std::string_view::npos ? std::string_view{} : text.substr(first);
}

std::string_view trim(std::string_view text) {
    text = trim_left(text);
    return text.substr(0, text.find_last_not_of(spaces) + 1);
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
    double to_metres(double number) const { return number / denominator * numerator; }
};
constexpr Unit metre{"m", 1.0, 1.0};
constexpr Unit centimetre{"cm", 1.0, 100.0};
constexpr Unit inch{"in", 254.0, 10000.0};
constexpr std::array units{metre, centimetre, Unit{"mm", 1.0, 1000.0}, inch};

const Unit& display_unit(doc::DisplayUnits units) {
    return units == doc::DisplayUnits::inches ? inch : centimetre;
}

} // namespace

std::optional<TypedValue> parse_typed_value(std::string_view text, doc::DisplayUnits bare_units) {
    if (text.size() > max_typed_text_bytes) {
        return std::nullopt;
    }
    std::string_view rest = trim(text);

    TypedValue typed;
    if (const char field = rest.empty() ? '\0' : lower(rest.front());
        field == 'u' || field == 'h') {
        typed.field = field == 'u' ? TypedField::u : TypedField::h;
        rest = trim_left(rest.substr(1));
        if (rest.empty() || rest.front() != '=') {
            return std::nullopt;
        }
        rest = trim_left(rest.substr(1));
    }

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
    rest = trim_left(rest.substr(static_cast<std::size_t>(end - rest.data())));

    // Finite: from_chars refuses what a double cannot hold, and no unit is longer than a metre.
    if (rest.empty()) {
        typed.value_m = display_unit(bare_units).to_metres(negative ? -number : number);
        return typed;
    }
    for (const Unit& unit : units) {
        if (std::ranges::equal(rest, unit.name, {}, lower)) {
            typed.value_m = unit.to_metres(negative ? -number : number);
            return typed;
        }
    }
    return std::nullopt;
}

std::string format_length(double length_m, doc::DisplayUnits units) {
    const Unit& unit = display_unit(units);
    if (std::isnan(length_m)) {
        return "nan " + std::string(unit.name);
    }
    // Centimetres to a millimetre, inches to a hundredth.
    const int decimals = units == doc::DisplayUnits::inches ? 2 : 1;
    const double number = length_m / unit.numerator * unit.denominator;
    // The longest fixed text of a double: 309 digits, a sign, a point and the decimals.
    std::array<char, 320> buffer{};
    const auto [end, error] = std::to_chars(buffer.data(), buffer.data() + buffer.size(), number,
                                            std::chars_format::fixed, decimals);
    std::string text(buffer.data(), error == std::errc{} ? end : buffer.data());
    if (text.find('.') != std::string::npos) {
        text.erase(text.find_last_not_of('0') + 1);
        if (text.back() == '.') {
            text.pop_back();
        }
    }
    if (text == "-0") {
        text = "0";
    }
    return text + " " + std::string(unit.name);
}

} // namespace cs::editor
