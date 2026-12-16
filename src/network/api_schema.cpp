#include "network/api_schema.hpp"

#include <algorithm>
#include <cstdio>

namespace btxr {

std::size_t code_points(std::string_view s) {
    // Input is valid UTF-8 (the JSON parser rejects anything else), so every
    // byte that is not a continuation byte starts a code point.
    std::size_t n = 0;
    for (char c : s) {
        n += (static_cast<unsigned char>(c) & 0xC0) != 0x80;
    }
    return n;
}

std::string truncate_code_points(std::string s, std::size_t max) {
    std::size_t n = 0;
    for (std::size_t i = 0; i < s.size(); ++i) {
        if ((static_cast<unsigned char>(s[i]) & 0xC0) != 0x80 && n++ == max) {
            s.resize(i);
            break;
        }
    }
    return s;
}

namespace {

bool is_digits(std::string_view s, std::size_t pos, std::size_t count) {
    if (pos + count > s.size()) {
        return false;
    }
    for (std::size_t i = pos; i < pos + count; ++i) {
        if (s[i] < '0' || s[i] > '9') {
            return false;
        }
    }
    return true;
}

int number_at(std::string_view s, std::size_t pos, std::size_t count) {
    int v = 0;
    for (std::size_t i = pos; i < pos + count; ++i) {
        v = v * 10 + (s[i] - '0');
    }
    return v;
}

} // namespace

bool is_rfc3339(std::string_view s) {
    if (s.size() < 20 || !is_digits(s, 0, 4) || s[4] != '-' || !is_digits(s, 5, 2) || s[7] != '-' ||
        !is_digits(s, 8, 2) || s[10] != 'T' || !is_digits(s, 11, 2) || s[13] != ':' || !is_digits(s, 14, 2) ||
        s[16] != ':' || !is_digits(s, 17, 2)) {
        return false;
    }
    const int month = number_at(s, 5, 2), day = number_at(s, 8, 2);
    if (month < 1 || month > 12 || day < 1 || day > 31 || number_at(s, 11, 2) > 23 ||
        number_at(s, 14, 2) > 59 || number_at(s, 17, 2) > 60) {
        return false;
    }
    std::size_t pos = 19;
    if (s[pos] == '.') {
        const std::size_t start = ++pos;
        while (pos < s.size() && s[pos] >= '0' && s[pos] <= '9') {
            ++pos;
        }
        if (pos == start || pos - start > 9) {
            return false;
        }
    }
    std::string_view zone = s.substr(pos);
    if (zone == "Z") {
        return true;
    }
    return zone.size() == 6 && (zone[0] == '+' || zone[0] == '-') && is_digits(zone, 1, 2) &&
           zone[3] == ':' && is_digits(zone, 4, 2) && number_at(zone, 1, 2) <= 23 &&
           number_at(zone, 4, 2) <= 59;
}

std::string format_number(double v) {
    char buf[32];
    std::snprintf(buf, sizeof buf, "%.6g", v);
    return buf;
}

bool is_valid_code(std::string_view code) {
    if (code.empty() || code.size() > 64 || code[0] < 'a' || code[0] > 'z') {
        return false;
    }
    return std::ranges::all_of(code, [](char c) {
        return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_' || c == '.' || c == '-';
    });
}

} // namespace btxr
