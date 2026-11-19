#pragma once

#include <cstddef>
#include <functional>
#include <string>
#include <string_view>

namespace btxr {

// Whether the HUD font (including its fallbacks) can draw a code point.
using GlyphCheck = std::function<bool(char32_t)>;

// Restricts text to what the HUD can draw (spec 16, D-104). Printable ASCII,
// Latin-1 Supplement and Latin Extended-A are always kept. Other visible code
// points are kept when `has_glyph` says the font covers them; controls,
// invisible formatting, combining marks and private-use code points never
// are. Emoji presentation selectors (U+FE0E, U+FE0F) are dropped. Malformed
// UTF-8 and anything else is replaced by '?'.
// The result is valid UTF-8 of at most `max_code_points` code points; longer
// input is truncated with a trailing "...".
std::string sanitize_hud_text(std::string_view input, std::size_t max_code_points = 256,
                              const GlyphCheck& has_glyph = {});

} // namespace btxr
