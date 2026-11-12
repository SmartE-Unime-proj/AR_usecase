#include "hud/calibration.hpp"

#include <doctest/doctest.h>

using namespace btxr;

TEST_CASE("calibration adjusts the working mapping immediately") {
    MappingConfig base;
    base.scale = 1.2;
    base.offset = {0.1, -0.1};
    CalibrationSession s(base);

    CHECK(s.apply(CalibrationAction::OffsetRight) == CalibrationOutcome::Continue);
    CHECK(s.working().offset.x == doctest::Approx(0.105));
    s.apply(CalibrationAction::OffsetUp);
    CHECK(s.working().offset.y == doctest::Approx(-0.105));
    s.apply(CalibrationAction::IncreaseScale);
    CHECK(s.working().scale == doctest::Approx(1.21));
    s.apply(CalibrationAction::ToggleFlipX);
    CHECK(s.working().flip_x);
    CHECK(s.original() == base);
}

TEST_CASE("calibration reset returns to identity but keeps the safe area") {
    MappingConfig base;
    base.safe_area = {0.1, 0.1, 0.8, 0.8};
    base.scale = 0.7;
    base.flip_x = true;
    CalibrationSession s(base);
    s.apply(CalibrationAction::Reset);
    CHECK(s.working().scale == 1.0);
    CHECK(s.working().offset == Vec2{0, 0});
    CHECK_FALSE(s.working().flip_x);
    CHECK(s.working().safe_area == base.safe_area);
}

TEST_CASE("calibration cancel restores the original and accept keeps changes") {
    MappingConfig base;
    CalibrationSession cancel(base);
    cancel.apply(CalibrationAction::OffsetLeft);
    CHECK(cancel.apply(CalibrationAction::Cancel) == CalibrationOutcome::Cancelled);
    CHECK(cancel.working() == base);

    CalibrationSession accept(base);
    accept.apply(CalibrationAction::DecreaseScale);
    CHECK(accept.apply(CalibrationAction::Accept) == CalibrationOutcome::Accepted);
    CHECK(accept.working().scale == doctest::Approx(0.99));
}

TEST_CASE("calibration scale is bounded") {
    MappingConfig base;
    base.scale = CalibrationSession::kMinScale;
    CalibrationSession s(base);
    s.apply(CalibrationAction::DecreaseScale);
    CHECK(s.working().scale == doctest::Approx(CalibrationSession::kMinScale));
}

TEST_CASE("Tab switches between the mapping and the HUD area") {
    CalibrationSession s(MappingConfig{});
    CHECK(s.target() == CalibrationTarget::Mapping);
    CHECK(s.apply(CalibrationAction::SwitchTarget) == CalibrationOutcome::Continue);
    CHECK(s.target() == CalibrationTarget::SafeArea);
    s.apply(CalibrationAction::SwitchTarget);
    CHECK(s.target() == CalibrationTarget::Mapping);
}

TEST_CASE("HUD-area target moves and resizes the safe area only") {
    MappingConfig base;
    base.safe_area = {0.1, 0.1, 0.8, 0.8};
    base.scale = 1.1;
    CalibrationSession s(base);
    s.apply(CalibrationAction::SwitchTarget);

    s.apply(CalibrationAction::OffsetRight);
    s.apply(CalibrationAction::OffsetDown);
    CHECK(s.working().safe_area.left == doctest::Approx(0.105));
    CHECK(s.working().safe_area.top == doctest::Approx(0.105));
    CHECK(s.working().offset == Vec2{0, 0});

    // Resizing keeps the center.
    s.apply(CalibrationAction::IncreaseScale);
    CHECK(s.working().safe_area.width == doctest::Approx(0.81));
    CHECK(s.working().safe_area.left == doctest::Approx(0.1));
    s.apply(CalibrationAction::DecreaseHeight);
    CHECK(s.working().safe_area.height == doctest::Approx(0.79));
    CHECK(s.working().safe_area.top == doctest::Approx(0.11));
    s.apply(CalibrationAction::IncreaseHeight);
    CHECK(s.working().safe_area.height == doctest::Approx(0.8));

    s.apply(CalibrationAction::ToggleFlipX);
    CHECK_FALSE(s.working().flip_x);
    CHECK(s.working().scale == doctest::Approx(1.1));
}

TEST_CASE("the HUD area stays on screen and above its minimum size") {
    MappingConfig base;
    base.safe_area = {0.0, 0.0, 1.0, 1.0};
    CalibrationSession s(base);
    s.apply(CalibrationAction::SwitchTarget);
    s.apply(CalibrationAction::OffsetLeft);
    s.apply(CalibrationAction::OffsetUp);
    s.apply(CalibrationAction::IncreaseScale);
    s.apply(CalibrationAction::IncreaseHeight);
    CHECK(s.working().safe_area == Rect{0.0, 0.0, 1.0, 1.0});

    for (int i = 0; i < 400; ++i) {
        s.apply(CalibrationAction::DecreaseScale);
        s.apply(CalibrationAction::DecreaseHeight);
    }
    CHECK(s.working().safe_area.width == doctest::Approx(CalibrationSession::kMinAreaSize));
    CHECK(s.working().safe_area.height == doctest::Approx(CalibrationSession::kMinAreaSize));
    for (int i = 0; i < 400; ++i) {
        s.apply(CalibrationAction::OffsetRight);
        s.apply(CalibrationAction::OffsetDown);
    }
    CHECK(s.working().safe_area.right() == doctest::Approx(1.0));
    CHECK(s.working().safe_area.bottom() == doctest::Approx(1.0));
}

TEST_CASE("reset applies to the current target and cancel restores both") {
    MappingConfig base;
    base.safe_area = {0.1, 0.1, 0.8, 0.8};
    base.scale = 0.7;
    CalibrationSession s(base);
    s.apply(CalibrationAction::SwitchTarget);
    s.apply(CalibrationAction::OffsetLeft);
    s.apply(CalibrationAction::Reset);
    CHECK(s.working().safe_area == base.safe_area);
    CHECK(s.working().scale == doctest::Approx(0.7));

    s.apply(CalibrationAction::OffsetLeft);
    s.apply(CalibrationAction::SwitchTarget);
    s.apply(CalibrationAction::IncreaseScale);
    // Shift+Up/Down only resize the HUD area.
    s.apply(CalibrationAction::IncreaseHeight);
    CHECK(s.working().scale == doctest::Approx(0.71));
    CHECK(s.apply(CalibrationAction::Cancel) == CalibrationOutcome::Cancelled);
    CHECK(s.working() == base);
}
