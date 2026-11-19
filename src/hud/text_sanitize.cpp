#include "hud/text_sanitize.hpp"

#include <cstdint>

namespace btxr {
namespace {

// Decodes one UTF-8 sequence starting at s[i]. On success returns the code
// point and advances i; on failure returns -1 and advances past one byte.
std::int32_t decode_one(std::string_view s, std::size_t& i) {
    auto byte = [&](std::size_t k) { return static_cast<unsigned char>(s[k]); };
    unsigned char b0 = byte(i);
    if (b0 < 0x80) {
        ++i;
        return b0;
    }
    int len = 0;
    std::int32_t cp = 0;
    std::int32_t min = 0;
    if ((b0 & 0xE0) == 0xC0) {
        len = 2, cp = b0 & 0x1F, min = 0x80;
    } else if ((b0 & 0xF0) == 0xE0) {
        len = 3, cp = b0 & 0x0F, min = 0x800;
    } else if ((b0 & 0xF8) == 0xF0) {
        len = 4, cp = b0 & 0x07, min = 0x10000;
    } else {
        ++i;
        return -1;
    }
    if (i + static_cast<std::size_t>(len) > s.size()) {
        ++i;
        return -1;
    }
    for (int k = 1; k < len; ++k) {
        unsigned char b = byte(i + static_cast<std::size_t>(k));
        if ((b & 0xC0) != 0x80) {
            ++i;
            return -1;
        }
        cp = (cp << 6) | (b & 0x3F);
    }
    if (cp < min || cp > 0x10FFFF || (cp >= 0xD800 && cp <= 0xDFFF)) {
        ++i;
        return -1;
    }
    i += static_cast<std::size_t>(len);
    return cp;
}

// Always drawable: the guaranteed restricted Latin repertoire (spec 16).
bool is_latin(std::int32_t cp) {
    return (cp >= 0x20 && cp <= 0x7E) || (cp >= 0xA0 && cp <= 0x17F);
}

// Code points that are invisible, reorder or combine with their neighbours,
// or have no agreed glyph. Shown as '?' even when the font maps them, so a
// service cannot hide or disguise text on the HUD.
bool is_never_drawn(std::int32_t cp) {
    return cp < 0x20 || (cp >= 0x7F && cp <= 0x9F) || // controls
           (cp >= 0x300 && cp <= 0x36F) ||            // combining diacritical marks
           (cp >= 0x1AB0 && cp <= 0x1AFF) || (cp >= 0x1DC0 && cp <= 0x1DFF) ||
           (cp >= 0x20D0 && cp <= 0x20FF) || (cp >= 0xFE20 && cp <= 0xFE2F) || // more combining marks
           (cp >= 0x200B && cp <= 0x200F) ||                  // zero-width characters, directional marks
           (cp >= 0x2028 && cp <= 0x202E) ||                  // separators, directional embeddings
           (cp >= 0x2060 && cp <= 0x206F) ||                  // invisible operators, directional isolates
           cp == 0xFEFF || (cp >= 0xFFF9 && cp <= 0xFFFB) ||  // byte order mark, annotations
           (cp >= 0xE000 && cp <= 0xF8FF) || cp >= 0xF0000 || // private use
           (cp >= 0xFDD0 && cp <= 0xFDEF) || (cp & 0xFFFE) == 0xFFFE || // noncharacters
           (cp >= 0xE0000 && cp <= 0xE007F);                            // tags
}

// Text and emoji presentation selectors, common after symbols such as U+2615.
bool is_presentation_selector(std::int32_t cp) {
    return cp == 0xFE0E || cp == 0xFE0F;
}

void append_utf8(std::string& out, std::int32_t cp) {
    auto put = [&](std::int32_t byte) { out.push_back(static_cast<char>(byte)); };
    if (cp < 0x80) {
        put(cp);
    } else if (cp < 0x800) {
        put(0xC0 | (cp >> 6));
        put(0x80 | (cp & 0x3F));
    } else if (cp < 0x10000) {
        put(0xE0 | (cp >> 12));
        put(0x80 | ((cp >> 6) & 0x3F));
        put(0x80 | (cp & 0x3F));
    } else {
        put(0xF0 | (cp >> 18));
        put(0x80 | ((cp >> 12) & 0x3F));
        put(0x80 | ((cp >> 6) & 0x3F));
        put(0x80 | (cp & 0x3F));
    }
}

} // namespace

std::string sanitize_hud_text(std::string_view input, std::size_t max_code_points,
                              const GlyphCheck& has_glyph) {
    const std::size_t keep = max_code_points >= 3 ? max_code_points - 3 : 0;
    std::string out;
    out.reserve(input.size());
    std::size_t count = 0;
    std::size_t keep_bytes = 0; // Length of `out` after `keep` code points.
    std::size_t i = 0;
    while (i < input.size()) {
        const std::int32_t cp = decode_one(input, i);
        if (is_presentation_selector(cp)) {
            continue;
        }
        if (count == max_code_points) {
            // Replace the tail with an ellipsis, keeping within the limit.
            out.resize(keep_bytes);
            out.append(max_code_points - keep, '.');
            return out;
        }
        const bool drawable = is_latin(cp) || (cp >= 0 && !is_never_drawn(cp) && has_glyph &&
                                               has_glyph(static_cast<char32_t>(cp)));
        append_utf8(out, drawable ? cp : '?');
        if (++count == keep) {
            keep_bytes = out.size();
        }
    }
    return out;
}

} // namespace btxr
