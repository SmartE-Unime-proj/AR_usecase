#include "actions/uuid.hpp"

#include <array>

namespace btxr {

std::string format_uuid_v7(std::uint64_t unix_ms, std::span<const std::uint8_t, 10> random) {
    std::array<std::uint8_t, 16> b{};
    for (int i = 0; i < 6; ++i) {
        b[static_cast<std::size_t>(i)] = static_cast<std::uint8_t>(unix_ms >> (8 * (5 - i)));
    }
    b[6] = static_cast<std::uint8_t>(0x70 | (random[0] & 0x0F)); // Version 7.
    b[7] = random[1];
    b[8] = static_cast<std::uint8_t>(0x80 | (random[2] & 0x3F)); // Variant 10.
    for (std::size_t i = 9; i < 16; ++i) {
        b[i] = random[i - 6];
    }

    static constexpr char kHex[] = "0123456789abcdef";
    std::string out;
    out.reserve(36);
    for (std::size_t i = 0; i < b.size(); ++i) {
        if (i == 4 || i == 6 || i == 8 || i == 10) {
            out += '-';
        }
        out += kHex[b[i] >> 4];
        out += kHex[b[i] & 0x0F];
    }
    return out;
}

} // namespace btxr
