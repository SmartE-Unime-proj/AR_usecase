#pragma once

// Common input model shared by all adapters (spec 9.1).

#include <variant>
#include <vector>

namespace btxr {

enum class InputAction {
    NextItem,
    PreviousItem,
    Activate,
    Back,
    Refresh,
    EnterCalibration,
    ToggleCameraFeed,
    ExitApplication,
    // Controls (spec 10, D-117): edit the highlighted control's draft.
    IncreaseValue,
    DecreaseValue,
    IncreaseValueLarge, // Ten steps.
    DecreaseValueLarge,
    Withdraw, // Withdraw the highlighted control's desired value.
};

enum class CalibrationAction {
    OffsetLeft,
    OffsetRight,
    OffsetUp,
    OffsetDown,
    IncreaseScale, // Wider HUD area in the SafeArea target.
    DecreaseScale,
    IncreaseHeight, // HUD-area target only.
    DecreaseHeight,
    SwitchTarget, // Mapping <-> HUD area.
    ToggleFlipX,
    Reset,
    Accept,
    Cancel
};

using InputEvent = std::variant<InputAction, CalibrationAction>;

// The active mode determines which action type an adapter emits for
// physical inputs that are shared between modes (for example arrow keys).
enum class InputMode { Hud, Calibration };

// Implemented by the keyboard adapter; any other input source plugs in here.
class InputAdapter {
public:
    virtual ~InputAdapter() = default;

    // Appends all events produced since the previous call.
    virtual void collect(InputMode mode, std::vector<InputEvent>& out) = 0;
};

const char* to_string(InputAction action);
const char* to_string(CalibrationAction action);

} // namespace btxr
