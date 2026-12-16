#include "network/api_schema.hpp"

#include <doctest/doctest.h>

#include <string>

using namespace btxr;

TEST_CASE("code points are counted and truncated on UTF-8 boundaries") {
    CHECK(code_points("") == 0);
    CHECK(code_points("abc") == 3);
    CHECK(code_points("\xC2\xB0"
                      "C") == 2); // "°C"
    CHECK(truncate_code_points("abcdef", 3) == "abc");
    CHECK(truncate_code_points("ab", 3) == "ab");
    CHECK(truncate_code_points("\xC2\xB0\xC2\xB0\xC2\xB0", 2) == "\xC2\xB0\xC2\xB0");
}

TEST_CASE("RFC 3339 timestamps") {
    CHECK(is_rfc3339("2026-11-09T11:40:00Z"));
    CHECK(is_rfc3339("2026-11-09T11:40:00.123+01:00"));
    CHECK(is_rfc3339("2026-11-09T11:40:00-05:30"));
    CHECK_FALSE(is_rfc3339("2026-11-09 11:40:00Z"));
    CHECK_FALSE(is_rfc3339("2026-11-09T11:40:00"));
    CHECK_FALSE(is_rfc3339("2026-13-09T11:40:00Z"));
    CHECK_FALSE(is_rfc3339(""));
}

TEST_CASE("numbers are formatted compactly") {
    CHECK(format_number(28.4) == "28.4");
    CHECK(format_number(1500.0) == "1500");
    CHECK(format_number(-0.5) == "-0.5");
}

TEST_CASE("action ids") {
    CHECK(is_valid_code("test.start"));
    CHECK(is_valid_code("a"));
    CHECK_FALSE(is_valid_code("Test"));
    CHECK_FALSE(is_valid_code("1abc"));
    CHECK_FALSE(is_valid_code(""));
    CHECK_FALSE(is_valid_code("a" + std::string(64, 'b')));
}
