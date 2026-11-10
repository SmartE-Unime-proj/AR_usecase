#pragma once

// Diagnostic decoding of JWT claims (spec 12.3, 12.5). The signature is not
// verified, so the claims are never treated as proof of authorization. Only
// the non-sensitive claims below are extracted for logging.

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

namespace btxr {

struct JwtClaims {
    std::optional<std::string> subject;
    std::optional<std::string> issuer;
    std::optional<std::string> audience;    // Arrays are joined with ','.
    std::optional<std::int64_t> expires_at; // Seconds since the Unix epoch.
    std::optional<std::int64_t> not_before;
};

// Returns nothing if the token is not a three-part JWS with a JSON object
// payload. Claim strings are truncated to 128 bytes.
std::optional<JwtClaims> decode_jwt_claims(std::string_view token);

} // namespace btxr
