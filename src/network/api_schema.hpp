#pragma once

// Bounds and text helpers shared by the response parsers (spec 11.9,
// docs/api-s4t.md). The btxr parsers that used to live here were removed
// with that protocol (D-116).

#include <cstddef>
#include <string>
#include <string_view>

namespace btxr {

// Defensive bounds (spec 11.9). Lengths are in code points.
inline constexpr std::size_t kMaxDeviceName = 80;
inline constexpr std::size_t kMaxFieldLabel = 40;
inline constexpr std::size_t kMaxFormattedValue = 40;
inline constexpr std::size_t kMaxFieldsRead = 64;  // Sensors read from `reported`.
inline constexpr std::size_t kMaxFieldsShown = 24; // The rest is "+N more" (D-119).
inline constexpr std::size_t kMaxControls = 32;
inline constexpr std::size_t kMaxErrorMessage = 256;
inline constexpr std::size_t kMaxResponseBytes = 65536;

// Number of code points in valid UTF-8.
std::size_t code_points(std::string_view s);
// The first `max` code points of valid UTF-8.
std::string truncate_code_points(std::string s, std::size_t max);
// RFC 3339 date-time: YYYY-MM-DDTHH:MM:SS[.frac](Z|+HH:MM|-HH:MM).
bool is_rfc3339(std::string_view s);
// Shortest readable form of a number for the HUD ("%.6g").
std::string format_number(double v);

} // namespace btxr
