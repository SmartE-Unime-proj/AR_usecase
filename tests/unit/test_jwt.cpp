#include "network/jwt.hpp"

#include <doctest/doctest.h>

#include <optional>
#include <string>
#include <string_view>

using namespace btxr;

namespace {

constexpr std::string_view kHeader = "eyJhbGciOiJSUzI1NiIsInR5cCI6IkpXVCJ9";
// {"sub":"operator-7","iss":"https://idp.example","aud":["beasttagxr","devices"],
//  "exp":1793000000,"nbf":1792990000,"scope":"devices:read"}
constexpr std::string_view kPayload = "eyJzdWIiOiJvcGVyYXRvci03IiwiaXNzIjoiaHR0cHM6Ly9pZHAuZXhhbXBsZSIs"
                                      "ImF1ZCI6WyJiZWFzdHRhZ3hyIiwiZGV2aWNlcyJdLCJleHAiOjE3OTMwMDAwMDAs"
                                      "Im5iZiI6MTc5Mjk5MDAwMCwic2NvcGUiOiJkZXZpY2VzOnJlYWQifQ";

std::string token(std::string_view payload, std::string_view signature = "c2lnbmF0dXJl") {
    return std::string(kHeader) + "." + std::string(payload) + "." + std::string(signature);
}

// REQUIRE stops the test case; value_or keeps the access checked.
JwtClaims required(const std::optional<JwtClaims>& o) {
    REQUIRE(o.has_value());
    return o.value_or(JwtClaims{});
}

} // namespace

TEST_CASE("JWT claims are decoded for diagnostics") {
    const JwtClaims claims = required(decode_jwt_claims(token(kPayload)));
    CHECK(claims.subject == "operator-7");
    CHECK(claims.issuer == "https://idp.example");
    CHECK(claims.audience == "beasttagxr,devices");
    CHECK(claims.expires_at == 1793000000);
    CHECK(claims.not_before == 1792990000);
}

TEST_CASE("JWT with a string audience and missing claims") {
    const JwtClaims claims =
        required(decode_jwt_claims(token("eyJzdWIiOiJ4IiwiYXVkIjoiYmVhc3R0YWd4ciJ9", "")));
    CHECK(claims.subject == "x");
    CHECK(claims.audience == "beasttagxr");
    CHECK_FALSE(claims.issuer.has_value());
    CHECK_FALSE(claims.expires_at.has_value());
}

TEST_CASE("malformed tokens yield no claims") {
    CHECK_FALSE(decode_jwt_claims(""));
    CHECK_FALSE(decode_jwt_claims("opaque-dev-token"));
    CHECK_FALSE(decode_jwt_claims(token("!!!")));
    CHECK_FALSE(decode_jwt_claims(token("WzEsMl0"))); // Payload is an array.
    CHECK_FALSE(decode_jwt_claims("a.b.c.d"));
}
