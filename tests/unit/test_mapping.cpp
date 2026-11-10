#include "hud/mapping.hpp"

#include <doctest/doctest.h>

#include <numbers>

using namespace btxr;

TEST_CASE("normalization to the detection region") {
    Rect roi{100, 50, 800, 400};
    Vec2 n = normalize_to_roi({500, 250}, roi);
    CHECK(n.x == doctest::Approx(0.5));
    CHECK(n.y == doctest::Approx(0.5));
    Vec2 outside = normalize_to_roi({0, 0}, roi);
    CHECK(outside.x == doctest::Approx(-0.125));
    CHECK(outside.y == doctest::Approx(-0.125));
}

TEST_CASE("identity mapping places the camera frame in the safe area") {
    MappingConfig m;
    m.safe_area = {0.05, 0.05, 0.90, 0.90};
    Vec2 tl = map_to_hud({0.0, 0.0}, m);
    Vec2 c = map_to_hud({0.5, 0.5}, m);
    Vec2 br = map_to_hud({1.0, 1.0}, m);
    CHECK(tl.x == doctest::Approx(0.05));
    CHECK(tl.y == doctest::Approx(0.05));
    CHECK(c.x == doctest::Approx(0.5));
    CHECK(c.y == doctest::Approx(0.5));
    CHECK(br.x == doctest::Approx(0.95));
    CHECK(br.y == doctest::Approx(0.95));
}

TEST_CASE("scale and offset follow the specified formula") {
    MappingConfig m;
    m.safe_area = {0.1, 0.2, 0.8, 0.6};
    m.scale = 1.5;
    m.offset = {-0.25, 0.1};
    // raw = n * scale + offset; hud = safe_left + raw * safe_width
    Vec2 h = map_to_hud({0.4, 0.6}, m);
    CHECK(h.x == doctest::Approx(0.1 + (0.4 * 1.5 - 0.25) * 0.8));
    CHECK(h.y == doctest::Approx(0.2 + (0.6 * 1.5 + 0.1) * 0.6));
}

TEST_CASE("horizontal flip mirrors before scale and offset") {
    MappingConfig m;
    m.safe_area = {0, 0, 1, 1};
    m.flip_x = true;
    m.offset = {0.1, 0.0};
    Vec2 h = map_to_hud({0.2, 0.3}, m);
    CHECK(h.x == doctest::Approx(0.9));
    CHECK(h.y == doctest::Approx(0.3));
}

TEST_CASE("mapped coordinates are never clamped") {
    MappingConfig m;
    m.scale = 2.0;
    Vec2 h = map_to_hud({1.0, -0.2}, m);
    CHECK(h.x > 1.0);
    CHECK(h.y < 0.0);
}

TEST_CASE("off-screen arrow is absent inside the safe area") {
    Rect safe{0.05, 0.05, 0.90, 0.90};
    CHECK_FALSE(offscreen_arrow({0.5, 0.5}, safe, 16.0 / 9.0));
    CHECK_FALSE(offscreen_arrow({0.05, 0.95}, safe, 16.0 / 9.0));
}

TEST_CASE("off-screen arrow lies on the boundary toward the target") {
    Rect safe{0.1, 0.1, 0.8, 0.8};

    auto right = offscreen_arrow({1.5, 0.5}, safe, 1.0);
    REQUIRE(right);
    CHECK(right->position.x == doctest::Approx(0.9));
    CHECK(right->position.y == doctest::Approx(0.5));
    CHECK(right->angle_rad == doctest::Approx(0.0));

    auto above = offscreen_arrow({0.5, -1.0}, safe, 1.0);
    REQUIRE(above);
    CHECK(above->position.x == doctest::Approx(0.5));
    CHECK(above->position.y == doctest::Approx(0.1));
    CHECK(above->angle_rad == doctest::Approx(-std::numbers::pi / 2));

    // Diagonal target: exits through the nearer edge along the ray.
    auto diag = offscreen_arrow({1.3, 0.9}, safe, 1.0);
    REQUIRE(diag);
    CHECK(diag->position.x == doctest::Approx(0.9));
    CHECK(diag->position.y == doctest::Approx(0.5 + 0.4 * (0.4 / 0.8)));
}

TEST_CASE("off-screen arrow angle accounts for display aspect") {
    Rect safe{0, 0, 1, 1};
    // Equal normalized offsets on a 2:1 display are wider than tall.
    auto a = offscreen_arrow({1.5, 1.5}, safe, 2.0);
    REQUIRE(a);
    CHECK(a->angle_rad == doctest::Approx(std::atan2(1.0, 2.0)));
    CHECK(a->position.x == doctest::Approx(1.0));
    CHECK(a->position.y == doctest::Approx(1.0));
}
