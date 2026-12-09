// SPDX-License-Identifier: Apache-2.0

// path_text (issue M2-53): a path in UTF-8 for messages, which never throws, where path::string()
// throws on Windows for a name outside the code page.

#include <cs/core/path_text.hpp>

#include <catch2/catch_test_macros.hpp>

#include <filesystem>
#include <string>
#include <string_view>
#include <type_traits>

namespace {

std::string utf8(std::u8string_view text) {
    return {reinterpret_cast<const char*>(text.data()), text.size()};
}

} // namespace

static_assert(noexcept(cs::path_text(std::filesystem::path())));
static_assert(std::is_same_v<decltype(cs::path_text(std::filesystem::path())), std::string>);

TEST_CASE("path_text gives an ASCII name as it is", "[core][path_text]") {
    CHECK(cs::path_text(std::filesystem::path()).empty());
    CHECK(cs::path_text("project.json") == "project.json");
    const std::filesystem::path path = std::filesystem::path("gallery") / "project.json";
    CHECK(cs::path_text(path) ==
          "gallery" + std::string(1, char(std::filesystem::path::preferred_separator)) +
              "project.json");
}

TEST_CASE("path_text gives a name outside every code page in UTF-8", "[core][path_text]") {
    // Latin with diacritics, Greek and CJK, and one character outside the Basic Multilingual
    // Plane (a surrogate pair in UTF-16): no Windows code page holds them all.
    const std::u8string_view name = u8"Ångström Ω 項目 𝄞";
    CHECK(cs::path_text(std::filesystem::path(name)) == utf8(name));
    CHECK(cs::path_text(std::filesystem::path(u8"folder") / name / u8"project.json") ==
          cs::path_text(std::filesystem::path(u8"folder")) +
              char(std::filesystem::path::preferred_separator) + utf8(name) +
              char(std::filesystem::path::preferred_separator) + "project.json");
}

#ifndef _WIN32
TEST_CASE("path_text replaces each byte that is not valid UTF-8 with U+FFFD", "[core][path_text]") {
    // Names elsewhere than Windows are bytes: a Latin-1 name, a truncated sequence, an overlong
    // form, a surrogate and a lead byte above U+10FFFF are all possible.
    const std::string fffd = "\xEF\xBF\xBD";
    CHECK(cs::path_text("\xC5ngstr\xF6m") == fffd + "ngstr" + fffd + "m");
    CHECK(cs::path_text("a\xE9\xA0") == "a" + fffd + fffd);     // truncated 3-byte sequence
    CHECK(cs::path_text("\xC0\xAF") == fffd + fffd);            // overlong '/'
    CHECK(cs::path_text("\xED\xA0\x80") == fffd + fffd + fffd); // U+D800
    CHECK(cs::path_text("\xF5\x80\x80\x80") == fffd + fffd + fffd + fffd);
    CHECK(cs::path_text("\xF4\x8F\xBF\xBF") == "\xF4\x8F\xBF\xBF"); // U+10FFFF is valid
}
#endif

#ifdef _WIN32
TEST_CASE("path_text replaces a lone surrogate with U+FFFD instead of throwing",
          "[core][path_text]") {
    // A name Windows allows but that is not valid UTF-16: u8string() throws for it.
    const std::wstring high_alone = {L'a', wchar_t(0xD800), L'b'};
    const std::wstring low_alone = {L'a', wchar_t(0xDC00)};
    const std::wstring reversed = {wchar_t(0xDC00), wchar_t(0xD800)};
    CHECK(cs::path_text(std::filesystem::path(high_alone)) == "a\xEF\xBF\xBD"
                                                              "b");
    CHECK(cs::path_text(std::filesystem::path(low_alone)) == "a\xEF\xBF\xBD");
    CHECK(cs::path_text(std::filesystem::path(reversed)) == "\xEF\xBF\xBD\xEF\xBF\xBD");
}
#endif
