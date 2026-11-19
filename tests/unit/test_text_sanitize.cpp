#include "hud/text_sanitize.hpp"

#include <doctest/doctest.h>

using namespace btxr;

namespace {

// A font that covers the check mark, the hot beverage, a combining acute
// accent, a private-use icon, a zero-width space, and a supplementary emoji.
bool fake_font(char32_t cp) {
    return cp == 0x2713 || cp == 0x2615 || cp == 0x0301 || cp == 0xE000 || cp == 0x200B || cp == 0x1F600;
}

} // namespace

TEST_CASE("HUD text keeps restricted Latin and replaces the rest") {
    CHECK(sanitize_hud_text("Laser Cutter 28.4 C") == "Laser Cutter 28.4 C");
    CHECK(sanitize_hud_text("Temp\xC2\xB0") == "Temp\xC2\xB0"); // degree sign
    CHECK(sanitize_hud_text("\xC5\xBDivot") == "\xC5\xBDivot"); // Z caron ('i' is not a hex digit)
    CHECK(sanitize_hud_text("a\nb\tc") == "a?b?c");
    CHECK(sanitize_hud_text("\xE2\x82\xAC") == "?");       // euro sign
    CHECK(sanitize_hud_text("\xF0\x9F\x98\x80!") == "?!"); // emoji
    CHECK(sanitize_hud_text("\xFF\xFEok") == "??ok");      // invalid bytes
    CHECK(sanitize_hud_text("\xC3") == "?");               // truncated
    CHECK(sanitize_hud_text("\xC0\xAF") == "??");          // overlong
}

TEST_CASE("HUD text is bounded") {
    CHECK(sanitize_hud_text("abcdef", 6) == "abcdef");
    CHECK(sanitize_hud_text("abcdefg", 6) == "abc...");
    CHECK(sanitize_hud_text("\xC3\xA9\xC3\xA9\xC3\xA9\xC3\xA9\xC3\xA9", 4) == "\xC3\xA9...");
}

TEST_CASE("HUD text keeps symbols the font can draw") {
    CHECK(sanitize_hud_text("Ready \xE2\x9C\x93", 256, fake_font) == "Ready \xE2\x9C\x93"); // check mark
    CHECK(sanitize_hud_text("134x \xE2\x98\x95", 256, fake_font) == "134x \xE2\x98\x95");   // hot beverage
    CHECK(sanitize_hud_text("\xF0\x9F\x98\x80!", 256, fake_font) == "\xF0\x9F\x98\x80!");   // 4-byte emoji
    CHECK(sanitize_hud_text("\xE2\x82\xAC", 256, fake_font) == "?");                        // not in the font
    CHECK(sanitize_hud_text("Temp\xC2\xB0", 256, [](char32_t) { return false; }) ==
          "Temp\xC2\xB0"); // Latin always
}

TEST_CASE("HUD text never passes invisible or combining code points to the font") {
    CHECK(sanitize_hud_text("e\xCC\x81", 256, fake_font) == "e?");         // combining acute
    CHECK(sanitize_hud_text("\xEE\x80\x80", 256, fake_font) == "?");       // private use
    CHECK(sanitize_hud_text("x\xE2\x80\x8By", 256, fake_font) == "x?y");   // zero-width space
    CHECK(sanitize_hud_text("\xE2\x80\xAEtxt", 256, fake_font) == "?txt"); // right-to-left override
    CHECK(sanitize_hud_text("\xC2\x85", 256, fake_font) == "?");           // C1 control
}

TEST_CASE("HUD text drops emoji presentation selectors") {
    CHECK(sanitize_hud_text("\xE2\x98\x95\xEF\xB8\x8F", 256, fake_font) == "\xE2\x98\x95");
    CHECK(sanitize_hud_text("\xE2\x9C\x93\xEF\xB8\x8E ok", 256, fake_font) == "\xE2\x9C\x93 ok");
    CHECK(sanitize_hud_text("\xE2\x98\x95\xEF\xB8\x8F") == "?"); // without a font check
    CHECK(sanitize_hud_text("abc\xEF\xB8\x8F", 3) == "abc");     // not counted toward the limit
}

TEST_CASE("HUD text truncates on code point boundaries for any UTF-8 length") {
    // Hot beverages are 3 bytes each, emoji 4 bytes.
    CHECK(sanitize_hud_text("\xE2\x98\x95\xE2\x98\x95\xE2\x98\x95\xE2\x98\x95\xE2\x98\x95", 4, fake_font) ==
          "\xE2\x98\x95...");
    CHECK(sanitize_hud_text("\xF0\x9F\x98\x80\xF0\x9F\x98\x80\xF0\x9F\x98\x80\xF0\x9F\x98\x80\xF0\x9F\x98\x80"
                            "\xF0\x9F\x98\x80",
                            5, fake_font) == "\xF0\x9F\x98\x80\xF0\x9F\x98\x80...");
    CHECK(sanitize_hud_text("\xE2\x98\x95\xC3\xA9xyzw", 5, fake_font) == "\xE2\x98\x95\xC3\xA9...");
}
