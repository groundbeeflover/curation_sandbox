// SPDX-License-Identifier: Apache-2.0

#include <cs/core/path_text.hpp>

#include <cstdint>
#include <string>

namespace cs {

namespace {

// Appends the code point as UTF-8: 1 to 4 bytes.
void append_utf8(std::string& out, std::uint32_t c) {
    if (c < 0x80) {
        out.push_back(static_cast<char>(c));
    } else if (c < 0x800) {
        out.push_back(static_cast<char>(0xC0 | (c >> 6)));
        out.push_back(static_cast<char>(0x80 | (c & 0x3F)));
    } else if (c < 0x10000) {
        out.push_back(static_cast<char>(0xE0 | (c >> 12)));
        out.push_back(static_cast<char>(0x80 | ((c >> 6) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | (c & 0x3F)));
    } else {
        out.push_back(static_cast<char>(0xF0 | (c >> 18)));
        out.push_back(static_cast<char>(0x80 | ((c >> 12) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | ((c >> 6) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | (c & 0x3F)));
    }
}

[[maybe_unused]] std::string utf16_to_utf8(const std::wstring& name) {
    constexpr std::uint32_t replacement = 0xFFFD;
    std::string out;
    out.reserve(name.size());
    for (std::size_t i = 0; i < name.size(); ++i) {
        const auto unit = static_cast<std::uint32_t>(name[i]) & 0xFFFF;
        if (unit >= 0xD800 && unit < 0xDC00) {
            // A high surrogate: whole only if a low one follows.
            const std::uint32_t next =
                i + 1 < name.size() ? static_cast<std::uint32_t>(name[i + 1]) & 0xFFFF : 0;
            if (next >= 0xDC00 && next < 0xE000) {
                append_utf8(out, 0x10000 + ((unit - 0xD800) << 10) + (next - 0xDC00));
                ++i;
            } else {
                append_utf8(out, replacement);
            }
        } else if (unit >= 0xDC00 && unit < 0xE000) {
            append_utf8(out, replacement); // a low surrogate on its own
        } else {
            append_utf8(out, unit);
        }
    }
    return out;
}

} // namespace

std::string path_text(const std::filesystem::path& path) noexcept {
    try {
#ifdef _WIN32
        return utf16_to_utf8(path.native());
#else
        return path.native();
#endif
    } catch (...) {
        // Only std::bad_alloc can reach here; "?" fits in every library's short-string buffer.
        return "?";
    }
}

} // namespace cs
