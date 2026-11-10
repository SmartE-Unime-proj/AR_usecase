#pragma once

#include <cstddef>
#include <string>
#include <string_view>

namespace btxr {

// Restricts text to the HUD's Latin repertoire (spec 16): printable ASCII,
// Latin-1 Supplement, and Latin Extended-A. Malformed UTF-8, control
// characters, and unsupported code points are each replaced by '?'.
// The result is valid UTF-8 of at most `max_code_points` code points; longer
// input is truncated with a trailing "...".
std::string sanitize_hud_text(std::string_view input, std::size_t max_code_points = 256);

} // namespace btxr
