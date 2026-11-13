#include "input/keyboard_adapter.hpp"

namespace btxr {

const char* to_string(InputAction action) {
    switch (action) {
    case InputAction::NextItem:
        return "next_item";
    case InputAction::PreviousItem:
        return "previous_item";
    case InputAction::Activate:
        return "activate";
    case InputAction::Back:
        return "back";
    case InputAction::Refresh:
        return "refresh";
    case InputAction::EnterCalibration:
        return "enter_calibration";
    case InputAction::ToggleCameraFeed:
        return "toggle_camera_feed";
    case InputAction::ExitApplication:
        return "exit_application";
    }
    return "unknown";
}

const char* to_string(CalibrationAction action) {
    switch (action) {
    case CalibrationAction::OffsetLeft:
        return "offset_left";
    case CalibrationAction::OffsetRight:
        return "offset_right";
    case CalibrationAction::OffsetUp:
        return "offset_up";
    case CalibrationAction::OffsetDown:
        return "offset_down";
    case CalibrationAction::IncreaseScale:
        return "increase_scale";
    case CalibrationAction::DecreaseScale:
        return "decrease_scale";
    case CalibrationAction::IncreaseHeight:
        return "increase_height";
    case CalibrationAction::DecreaseHeight:
        return "decrease_height";
    case CalibrationAction::SwitchTarget:
        return "switch_target";
    case CalibrationAction::ToggleFlipX:
        return "toggle_flip_x";
    case CalibrationAction::Reset:
        return "reset";
    case CalibrationAction::Accept:
        return "accept";
    case CalibrationAction::Cancel:
        return "cancel";
    }
    return "unknown";
}

namespace {

std::optional<InputEvent> translate_hud(const KeyPress& p) {
    if (p.repeat) {
        // Auto-repeat would make Activate or Back fire unintentionally.
        return std::nullopt;
    }
    switch (p.key) {
    case Key::Down:
        return InputAction::NextItem;
    case Key::Up:
        return InputAction::PreviousItem;
    case Key::Tab:
        return p.shift ? InputAction::PreviousItem : InputAction::NextItem;
    case Key::Enter:
    case Key::Space:
        return InputAction::Activate;
    case Key::Escape:
    case Key::Backspace:
        return InputAction::Back;
    case Key::R:
    case Key::F5:
        return InputAction::Refresh;
    case Key::C:
        return InputAction::EnterCalibration;
    case Key::V:
        return InputAction::ToggleCameraFeed;
    case Key::Q:
        return InputAction::ExitApplication;
    default:
        return std::nullopt;
    }
}

std::optional<InputEvent> translate_calibration(const KeyPress& p) {
    switch (p.key) {
    case Key::Left:
        return p.shift ? CalibrationAction::DecreaseScale : CalibrationAction::OffsetLeft;
    case Key::Right:
        return p.shift ? CalibrationAction::IncreaseScale : CalibrationAction::OffsetRight;
    case Key::Up:
        return p.shift ? CalibrationAction::IncreaseHeight : CalibrationAction::OffsetUp;
    case Key::Down:
        return p.shift ? CalibrationAction::DecreaseHeight : CalibrationAction::OffsetDown;
    default:
        break;
    }
    // Only continuous adjustments honour auto-repeat.
    if (p.repeat) {
        return std::nullopt;
    }
    switch (p.key) {
    case Key::Tab:
        return CalibrationAction::SwitchTarget;
    case Key::F:
        return CalibrationAction::ToggleFlipX;
    case Key::R:
        return CalibrationAction::Reset;
    case Key::Enter:
        return CalibrationAction::Accept;
    case Key::Escape:
        return CalibrationAction::Cancel;
    default:
        return std::nullopt;
    }
}

} // namespace

std::optional<InputEvent> translate_key(const KeyPress& press, InputMode mode) {
    return mode == InputMode::Hud ? translate_hud(press) : translate_calibration(press);
}

void KeyboardAdapter::collect(InputMode mode, std::vector<InputEvent>& out) {
    for (const KeyPress& p : pending_) {
        if (auto ev = translate_key(p, mode)) {
            out.push_back(*ev);
        }
    }
    pending_.clear();
}

} // namespace btxr
