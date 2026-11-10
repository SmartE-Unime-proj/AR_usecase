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
