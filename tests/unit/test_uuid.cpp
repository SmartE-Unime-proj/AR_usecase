#include "actions/uuid.hpp"

#include <doctest/doctest.h>

#include <array>
#include <cstdint>

using namespace btxr;

TEST_CASE("UUIDv7: timestamp, version and variant") {
    const std::array<std::uint8_t, 10> random{0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff};
    // 0x018fa7d48fd4 ms is the timestamp of the API example.
    const std::string id = format_uuid_v7(0x018fa7d48fd4, random);
    CHECK(id == "018fa7d4-8fd4-7fff-bfff-ffffffffffff");

    const std::array<std::uint8_t, 10> zero{};
    CHECK(format_uuid_v7(0, zero) == "00000000-0000-7000-8000-000000000000");
}

TEST_CASE("UUIDv7: random bytes fill the remaining positions in order") {
    const std::array<std::uint8_t, 10> random{0x0a, 0xbc, 0x3d, 0x01, 0x23, 0x45, 0x67, 0x89, 0xab, 0xcd};
    CHECK(format_uuid_v7(1, random) == "00000000-0001-7abc-bd01-23456789abcd");
}

TEST_CASE("UUIDv7: only 48 bits of the timestamp are used") {
    const std::array<std::uint8_t, 10> zero{};
    CHECK(format_uuid_v7(0xffff'0000'0000'0001, zero) == "00000000-0001-7000-8000-000000000000");
}
