// SPDX-License-Identifier: Apache-2.0

#include <cs/editor/tool.hpp>

#include <algorithm>
#include <cstddef>
#include <string_view>

namespace cs::editor {

std::optional<TypedValue> parse_typed_value(std::string_view text, doc::DisplayUnits bare_units) {
    if (text.size() > max_typed_text_bytes) {
        return std::nullopt;
    }
    std::string_view rest = text.substr(std::min(text.find_first_not_of(" \t"), text.size()));

    TypedValue typed;
    if (const char field = rest.empty() ? '\0' : rest.front();
        field == 'u' || field == 'U' || field == 'h' || field == 'H') {
        typed.field = field == 'u' || field == 'U' ? TypedField::u : TypedField::h;
        rest = rest.substr(std::min(rest.find_first_not_of(" \t", 1), rest.size()));
        if (rest.empty() || rest.front() != '=') {
            return std::nullopt;
        }
        rest.remove_prefix(1);
    }
    const std::optional<double> length_m = parse_length(rest, bare_units);
    if (!length_m) {
        return std::nullopt;
    }
    typed.value_m = *length_m;
    return typed;
}

} // namespace cs::editor
