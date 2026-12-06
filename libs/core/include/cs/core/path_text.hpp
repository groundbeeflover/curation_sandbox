// SPDX-License-Identifier: Apache-2.0

#pragma once

// A path as text for messages and names, in UTF-8, on every platform.
//
// path::string() is not that: on Windows it converts to the ANSI code page and throws
// std::system_error for a character outside it, so a message naming a folder called
// "Ångström Ω 項目" would replace the error it was reporting, or a project in that folder could
// not be opened at all. path::u8string() can throw too, for a Windows name that is not valid
// UTF-16 (a lone surrogate). path_text never throws.

#include <filesystem>
#include <string>

namespace cs {

// The path in UTF-8. On Windows, the UTF-16 name converted, with U+FFFD in place of a lone
// surrogate; elsewhere, the name's bytes, which are UTF-8 by convention, with U+FFFD in place of
// each byte that is not part of valid UTF-8. Never throws: if memory runs out, it returns "?".
std::string path_text(const std::filesystem::path& path) noexcept;

} // namespace cs
