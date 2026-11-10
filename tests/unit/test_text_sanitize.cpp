#include "hud/text_sanitize.hpp"

#include <doctest/doctest.h>

using namespace btxr;

TEST_CASE("HUD text keeps restricted Latin and replaces the rest") {
    CHECK(sanitize_hud_text("Laser Cutter 28.4 C") == "Laser Cutter 28.4 C");
    CHECK(sanitize_hud_text("Temp\xC2\xB0") == "Temp\xC2\xB0");               // degree sign
    CHECK(sanitize_hud_text("\xC5\xBD" "ivot") == "\xC5\xBD" "ivot");        // Z caron
    CHECK(sanitize_hud_text("a\nb\tc") == "a?b?c");
    CHECK(sanitize_hud_text("\xE2\x82\xAC") == "?");                         // euro sign
    CHECK(sanitize_hud_text("\xF0\x9F\x98\x80!") == "?!");                   // emoji
    CHECK(sanitize_hud_text("\xFF\xFEok") == "??ok");                        // invalid bytes
    CHECK(sanitize_hud_text("\xC3") == "?");                                 // truncated
    CHECK(sanitize_hud_text("\xC0\xAF") == "??");                            // overlong
}

TEST_CASE("HUD text is bounded") {
    CHECK(sanitize_hud_text("abcdef", 6) == "abcdef");
    CHECK(sanitize_hud_text("abcdefg", 6) == "abc...");
    CHECK(sanitize_hud_text("\xC3\xA9\xC3\xA9\xC3\xA9\xC3\xA9\xC3\xA9", 4) == "\xC3\xA9...");
}
