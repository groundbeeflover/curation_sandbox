// SPDX-License-Identifier: Apache-2.0

#pragma once

// Lengths as text for curators, in the project's display units (doc::ProjectSettings::
// display_units): read from what they type in the measurements box and in length fields, and
// written for guide labels and messages. The document itself is always in metres.

#include <cs/doc/document.hpp>

#include <cstddef>
#include <optional>
#include <string>
#include <string_view>

namespace cs::editor {

// The longest text parse_length reads; anything longer is refused.
inline constexpr std::size_t max_length_text_bytes = 64;

// Reads a length: a number with an optional unit, "m", "cm", "mm" or "in" (case-insensitive), in
// `bare_units` when there is none, so that "150" typed under a "150 cm" guide is 1.50 m. Spaces
// may surround each part. The number is decimal, with an optional sign, a '.' as the decimal
// point and an optional exponent. The length in metres is finite; it may be negative or zero.
//
//   in centimetres:  "425" -> 4.25 m    "4.25 m" -> 4.25 m    "2350mm" -> 2.35 m    "36in" ->
//   0.9144 m in inches:       "36"  -> 0.9144 m  "-2"     -> -0.0508 m "160 cm" -> 1.6 m
//
// nullopt for anything else: empty text, an unknown unit, a ',' for the decimal point, a number
// that is not finite or is beyond what a double holds either way (1e309, 1e-400), text after the
// unit, or more than max_length_text_bytes.
std::optional<double> parse_length(std::string_view text, doc::DisplayUnits bare_units);

// A length as the curator reads it in `units`: centimetres to the nearest millimetre, inches to
// the nearest hundredth, without trailing zeros, the number and the unit parse_length reads,
// separated by a space:
//
//   format_length(1.5, centimetres)    -> "150 cm"      format_length(0.9144, inches) -> "36 in"
//   format_length(4.2556, centimetres) -> "425.6 cm"    format_length(1.0, inches)    -> "39.37 in"
//
// A length that rounds to zero is "0 cm", never "-0 cm". parse_length reads the text back to
// within half the last digit shown, while it is at most max_length_text_bytes long (up to about
// 1e60 m). A length that is not finite, or too long to be finite in the unit (beyond about
// 1e306 m), gives "inf cm", "-inf cm" or "nan cm" (and so in inches), which it refuses.
std::string format_length(double length_m, doc::DisplayUnits units);

} // namespace cs::editor
