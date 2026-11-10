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

bool supported(std::int32_t cp) {
    return (cp >= 0x20 && cp <= 0x7E) || (cp >= 0xA0 && cp <= 0x17F);
}

void append_utf8(std::string& out, std::int32_t cp) {
    if (cp < 0x80) {
        out.push_back(static_cast<char>(cp));
    } else {
        // Only code points below 0x800 are supported.
        out.push_back(static_cast<char>(0xC0 | (cp >> 6)));
        out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    }
}

} // namespace

std::string sanitize_hud_text(std::string_view input, std::size_t max_code_points) {
    std::string out;
    out.reserve(input.size());
    std::size_t count = 0;
    std::size_t i = 0;
    while (i < input.size()) {
        if (count == max_code_points) {
            // Replace the tail with an ellipsis, keeping within the limit.
            std::size_t keep = max_code_points >= 3 ? max_code_points - 3 : 0;
            std::string trimmed;
            std::size_t n = 0;
            for (std::size_t j = 0; j < out.size() && n < keep; ++n) {
                std::size_t step = (static_cast<unsigned char>(out[j]) < 0x80) ? 1 : 2;
                trimmed.append(out, j, step);
                j += step;
            }
            trimmed.append(std::string(max_code_points - keep, '.'));
            return trimmed;
        }
        std::int32_t cp = decode_one(input, i);
        append_utf8(out, supported(cp) ? cp : '?');
        ++count;
    }
    return out;
}

} // namespace btxr
