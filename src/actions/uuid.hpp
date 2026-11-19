#pragma once

// Idempotency keys for action invocations (spec 11.6, docs/api.md 3.1).

#include <cstdint>
#include <span>
#include <string>

namespace btxr {

// Lowercase canonical UUID version 7 (RFC 9562) from the low 48 bits of a
// Unix time in milliseconds and 74 random bits. The caller supplies both, so
// the core stays free of clocks and random devices.
std::string format_uuid_v7(std::uint64_t unix_ms, std::span<const std::uint8_t, 10> random);

} // namespace btxr
