// SPDX-License-Identifier: Apache-2.0

#include <cs/core/path_text.hpp>

#include <cstdint>
#include <string>
#include <string_view>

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

// The length of the valid UTF-8 sequence at the start of `bytes` (RFC 3629: no overlong forms, no
// surrogates, nothing above U+10FFFF), or 0 if it is not one.
[[maybe_unused]] std::size_t utf8_sequence_length(std::string_view bytes) {
    const auto byte = [&](std::size_t i) { return static_cast<unsigned char>(bytes[i]); };
    const unsigned char lead = byte(0);
    if (lead < 0x80) {
        return 1;
    }
    std::size_t length = 0;
    unsigned char low = 0x80; // the range of the second byte, narrowed for some leads
    unsigned char high = 0xBF;
    if (lead >= 0xC2 && lead <= 0xDF) {
        length = 2;
    } else if (lead >= 0xE0 && lead <= 0xEF) {
        length = 3;
        low = lead == 0xE0 ? 0xA0 : 0x80;  // overlong
        high = lead == 0xED ? 0x9F : 0xBF; // surrogates
    } else if (lead >= 0xF0 && lead <= 0xF4) {
        length = 4;
        low = lead == 0xF0 ? 0x90 : 0x80;  // overlong
        high = lead == 0xF4 ? 0x8F : 0xBF; // above U+10FFFF
    } else {
        return 0;
    }
    if (bytes.size() < length || byte(1) < low || byte(1) > high) {
        return 0;
    }
    for (std::size_t i = 2; i < length; ++i) {
        if (byte(i) < 0x80 || byte(i) > 0xBF) {
            return 0;
        }
    }
    return length;
}

// The bytes as they are where they are valid UTF-8, with U+FFFD for each byte that is not.
[[maybe_unused]] std::string checked_utf8(std::string_view bytes) {
    std::string out;
    out.reserve(bytes.size());
    while (!bytes.empty()) {
        const std::size_t length = utf8_sequence_length(bytes);
        if (length == 0) {
            out += "\xEF\xBF\xBD";
            bytes.remove_prefix(1);
        } else {
            out.append(bytes.substr(0, length));
            bytes.remove_prefix(length);
        }
    }
    return out;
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
        return checked_utf8(path.native());
#endif
    } catch (...) {
        // Only std::bad_alloc can reach here; "?" fits in every library's short-string buffer.
        return "?";
    }
}

} // namespace cs
