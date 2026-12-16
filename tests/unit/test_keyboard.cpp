#include "input/keyboard_adapter.hpp"

#include <doctest/doctest.h>

using namespace btxr;

namespace {

template <typename T>
bool is(const std::optional<InputEvent>& ev, T expected) {
    return ev && std::holds_alternative<T>(*ev) && std::get<T>(*ev) == expected;
}

} // namespace

TEST_CASE("HUD bindings") {
    auto t = [](Key k, bool shift = false) { return translate_key({k, shift, false}, InputMode::Hud); };
    CHECK(is(t(Key::Down), InputAction::NextItem));
    CHECK(is(t(Key::Tab), InputAction::NextItem));
    CHECK(is(t(Key::Up), InputAction::PreviousItem));
    CHECK(is(t(Key::Tab, true), InputAction::PreviousItem));
    CHECK(is(t(Key::Enter), InputAction::Activate));
    CHECK(is(t(Key::Space), InputAction::Activate));
    CHECK(is(t(Key::Escape), InputAction::Back));
    CHECK(is(t(Key::Backspace), InputAction::Back));
    CHECK(is(t(Key::R), InputAction::Refresh));
    CHECK(is(t(Key::F5), InputAction::Refresh));
    CHECK(is(t(Key::C), InputAction::EnterCalibration));
    CHECK(is(t(Key::Q), InputAction::ExitApplication));
    CHECK(is(t(Key::V), InputAction::ToggleCameraFeed));
    // Phase 5 controls (spec 9.2, D-117).
    CHECK(is(t(Key::Right), InputAction::IncreaseValue));
    CHECK(is(t(Key::Left), InputAction::DecreaseValue));
    CHECK(is(t(Key::Right, true), InputAction::IncreaseValueLarge));
    CHECK(is(t(Key::Left, true), InputAction::DecreaseValueLarge));
    CHECK(is(t(Key::Delete), InputAction::Withdraw));
}

TEST_CASE("calibration bindings") {
    auto t = [](Key k, bool shift = false) {
        return translate_key({k, shift, false}, InputMode::Calibration);
    };
    CHECK(is(t(Key::Left), CalibrationAction::OffsetLeft));
    CHECK(is(t(Key::Right), CalibrationAction::OffsetRight));
    CHECK(is(t(Key::Up), CalibrationAction::OffsetUp));
    CHECK(is(t(Key::Down), CalibrationAction::OffsetDown));
    CHECK(is(t(Key::Left, true), CalibrationAction::DecreaseScale));
    CHECK(is(t(Key::Right, true), CalibrationAction::IncreaseScale));
    CHECK(is(t(Key::Up, true), CalibrationAction::IncreaseHeight));
    CHECK(is(t(Key::Down, true), CalibrationAction::DecreaseHeight));
    CHECK(is(t(Key::Tab), CalibrationAction::SwitchTarget));
    CHECK(is(t(Key::F), CalibrationAction::ToggleFlipX));
    CHECK(is(t(Key::R), CalibrationAction::Reset));
    CHECK(is(t(Key::Enter), CalibrationAction::Accept));
    CHECK(is(t(Key::Escape), CalibrationAction::Cancel));
    CHECK_FALSE(t(Key::Q));
    CHECK_FALSE(t(Key::V));
}

TEST_CASE("auto-repeat only drives continuous calibration adjustments") {
    CHECK_FALSE(translate_key({Key::Enter, false, true}, InputMode::Hud));
    CHECK_FALSE(translate_key({Key::V, false, true}, InputMode::Hud));
    CHECK_FALSE(translate_key({Key::F, false, true}, InputMode::Calibration));
    CHECK_FALSE(translate_key({Key::Tab, false, true}, InputMode::Calibration));
    CHECK(is(translate_key({Key::Left, false, true}, InputMode::Calibration), CalibrationAction::OffsetLeft));
    // Holding Left/Right steps a draft; Delete never repeats.
    CHECK(is(translate_key({Key::Right, false, true}, InputMode::Hud), InputAction::IncreaseValue));
    CHECK(is(translate_key({Key::Left, true, true}, InputMode::Hud), InputAction::DecreaseValueLarge));
    CHECK_FALSE(translate_key({Key::Delete, false, true}, InputMode::Hud));
    CHECK_FALSE(translate_key({Key::Delete}, InputMode::Calibration));
}

TEST_CASE("keyboard adapter drains pending presses") {
    KeyboardAdapter kb;
    kb.push({Key::Down});
    kb.push({Key::Q, false, true}); // Repeated: dropped.
    std::vector<InputEvent> out;
    kb.collect(InputMode::Hud, out);
    REQUIRE(out.size() == 1);
    out.clear();
    kb.collect(InputMode::Hud, out);
    CHECK(out.empty());
}
